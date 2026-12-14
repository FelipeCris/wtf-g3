#!/usr/bin/env python3
"""
asm_oracle.py -- Oraculo de desensamblado CEVA-X1622 via el ISS de TRACE32.

Por que un oraculo y no un ensamblador:
  El puerto CEVA de TRACE32 trae DESENSAMBLADOR pero no ensamblador en linea:
  `Data.Assemble` es inerte (no escribe en memoria ni da error). Tampoco hay SDK
  ni ensamblador de CEVA en disco. Por eso, para fijar encodings operando-precisos
  (sobre todo las instrucciones de 32 bits, cuyo byte bajo la tabla seewa-eks solo
  muestrea cada 0x100) usamos el DESENSAMBLADOR de TRACE32 como ORACULO: escribimos
  valores de instruccion candidatos en memoria, los cargamos en el ISS y leemos el
  mnemonico operando-preciso que decodifica el propio desensamblador de Lauterbach.
  Ver docs/temas/DSP_CEVA_AUTHORING.md (seccion "Encode de 32 bits: oraculo").

Modelo de bytes (validado 2026-12-13):
  - Nuestras imagenes almacenan cada parcel de 16 bits en little-endian
    (0x3CA0 -> bytes a0 3c).
  - El ISS hace fetch big-endian; por eso el flujo probado byte-swapea la imagen
    (trace32/swap16.py) antes de cargar.
  - Equivalencia confirmada: para que el ISS decodifique el valor de instruccion V
    (16 bits), la memoria debe contener los bytes big-endian de V (V>>8, V&0xFF).
    Un parcel 0x3CA0 (bytes 3c a0) -> "SQ.nop"; 0x0F33 (bytes 0f 33) -> "SC.mov a3,r3".
  - Instruccion de 32 bits: dos parcels [alto, bajo]; el desensamblador reporta el
    valor como (parcel0<<16)|parcel1 (parcel0 = mitad alta, convenio seewa-eks
    "undef 0xVVVV0000"). Comprobado: bytes a0 3c 33 0f -> "undef 0xA03C330F".

Este modulo REUTILIZA trace32/disasm_dsp.cmm y trace32/config.sim.t32; no inventa
un .cmm nuevo ni usa Data.Set (asi hereda el camino de carga ya validado).

Uso como libreria:
    from asm_oracle import OracleT32
    orc = OracleT32()                      # autodetecta TRACE32
    rows = orc.disasm_parcels([0x3CA0, 0x0F33])
    # rows -> [(0x1000,'3CA0','SQ.nop'), (0x1002,'0F33','SC.mov a3,r3')]

CLI:
    python -I asm_oracle.py --parcels 0x3CA0 0x0F33
    python -I asm_oracle.py --word32 0xA03C330F
    python -I asm_oracle.py --selftest

Variables de entorno:
    CEVA_T32_ROOT   raiz 'files' de TRACE32 (def. D:\\repo\\CEVA\\TRACE32\\files)
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TRACE32_DIR = os.path.join(HERE, "trace32")
DEFAULT_T32_ROOT = r"<CEVA_ROOT>\TRACE32\files"

# Linea de Data.List:  "   P:00000100 |3CA0            SQ.nop"            (16 bits)
#                      "   P:00000100 |A03C330F        undef 0xA03C330F"   (32 bits)
#                      "   P:0000050C |DB610000000D    SQ.call{t} ... || SC..."  (48 bits)
# El campo 'code' tiene 4/8/12/... hex; bundles muy largos pueden truncarse con '.'.
_LST_RE = re.compile(
    r"^\s*[A-Z]*:?([0-9A-Fa-f]{6,})\s*\|([0-9A-Fa-f]{4,}\.?)\s+(.*?)\s*$"
)


class OracleError(RuntimeError):
    pass


class OracleT32:
    """Desensamblador CEVA-X1622 via el ISS de TRACE32, usado como oraculo."""

    def __init__(self, t32_root=None, cpu="CEVA-X1622", loadaddr=0x1000):
        self.t32_root = t32_root or os.environ.get("CEVA_T32_ROOT", DEFAULT_T32_ROOT)
        self.cpu = cpu
        self.loadaddr = loadaddr
        self.exe = os.path.join(self.t32_root, "bin", "windows64", "t32mceva.exe")
        self.cmm = os.path.join(TRACE32_DIR, "disasm_dsp.cmm")
        self.cfg_template = os.path.join(TRACE32_DIR, "config.sim.t32")
        if not os.path.isfile(self.exe):
            raise OracleError("no se encuentra t32mceva.exe en %r "
                              "(define CEVA_T32_ROOT)" % self.exe)
        if not os.path.isfile(self.cmm):
            raise OracleError("falta disasm_dsp.cmm en %r" % self.cmm)
        if not os.path.isfile(self.cfg_template):
            raise OracleError("falta config.sim.t32 en %r" % self.cfg_template)

    # -- construccion del binario -------------------------------------------
    @staticmethod
    def parcels_to_be_bytes(parcels):
        """Lista de parcels de 16 bits -> bytes big-endian (lo que espera el ISS)."""
        out = bytearray()
        for p in parcels:
            if not (0 <= p <= 0xFFFF):
                raise OracleError("parcel fuera de rango 16 bits: 0x%X" % p)
            out += struct.pack(">H", p)  # big-endian: byte alto primero
        return bytes(out)

    @staticmethod
    def word32_to_parcels(v32):
        """Instruccion de 32 bits -> [parcel_alto, parcel_bajo]."""
        return [(v32 >> 16) & 0xFFFF, v32 & 0xFFFF]

    # -- ejecucion ----------------------------------------------------------
    def _fill_config(self, workdir):
        tmpl = open(self.cfg_template, "r", encoding="utf-8", errors="replace").read()
        cfg = tmpl.replace("__TRACE32_SYS__", self.t32_root).replace("__TMP__", workdir)
        path = os.path.join(workdir, "config.sim.t32")
        open(path, "w", encoding="utf-8").write(cfg)
        return path

    def disasm_parcels(self, parcels, count=None):
        """Desensambla una lista de parcels de 16 bits.

        Devuelve [(addr:int, code_hex:str, text:str), ...] en orden de direccion.
        'text' es el mnemonico operando-preciso tal cual lo imprime Data.List
        (sin la columna de etiqueta, que en codigo sintetico va vacia).
        """
        data = self.parcels_to_be_bytes(parcels)
        n = len(data)
        if n == 0:
            return []
        workdir = tempfile.mkdtemp(prefix="asm_oracle_")
        try:
            cfg = self._fill_config(workdir)
            binp = os.path.join(workdir, "probe.bin")
            outp = os.path.join(workdir, "probe.lst")
            open(binp, "wb").write(data)
            args = [
                self.exe, "-c", cfg, "-s", self.cmm,
                binp,
                "0x%X" % self.loadaddr,     # loadaddr
                "0x%X" % self.loadaddr,     # start
                "0x%X" % (n - 1),           # len (++len inclusivo)
                outp,
                self.cpu,
            ]
            proc = subprocess.run(args, capture_output=True, text=True, timeout=180)
            if not os.path.isfile(outp):
                raise OracleError("TRACE32 no genero el .lst (rc=%s)\n%s"
                                  % (proc.returncode, proc.stdout[-500:]))
            txt = open(outp, "r", encoding="utf-8", errors="replace").read()
            if "ERROR durante disasm" in txt:
                raise OracleError("el .cmm reporto error de disasm:\n%s" % txt[:300])
            rows = self._parse_lst(txt)
            if count is not None:
                rows = rows[:count]
            return rows
        finally:
            _rmtree_quiet(workdir)

    def disasm_word32(self, v32):
        """Desensambla una unica instruccion de 32 bits. Devuelve su fila o None."""
        rows = self.disasm_parcels(self.word32_to_parcels(v32))
        return rows[0] if rows else None

    @staticmethod
    def _parse_lst(txt):
        rows = []
        for line in txt.splitlines():
            if "addr/line" in line or "____" in line or "Data.List" in line:
                continue
            m = _LST_RE.match(line)
            if not m:
                continue
            addr = int(m.group(1), 16)
            code = m.group(2).rstrip(".").upper()  # '.' = display truncado
            text = m.group(3).strip()
            # Data.List agrega un comentario redundante tras varios espacios
            # (p.ej. el inmediato en decimal): "...,r3h   ; ...#4294967276,r3h".
            # Lo recortamos: la columna 'comment' no es parte del mnemonico.
            text = re.split(r"\s{2,};|\s+;\s", text, 1)[0].strip()
            if not text:
                continue
            rows.append((addr, code, text))
        return rows


def _rmtree_quiet(path):
    import shutil
    try:
        shutil.rmtree(path)
    except OSError:
        pass


# --------------------------------------------------------------------------
def _norm(s):
    """Normaliza mnemonico para comparar (colapsa espacios)."""
    return re.sub(r"\s+", " ", s.strip())


def cmd_selftest(_args):
    """Casos con respuesta conocida (validados a mano contra el ISS)."""
    orc = OracleT32()
    # Casos sinteticos + casos de FIRMWARE REAL (stock za530_pro, offset 0x500;
    # ver captures/scratch/t32/stock_0x500.lst). Los reales fijan que el oraculo
    # decodifica instrucciones de 16/32/48 bits como el desensamblador de DJI.
    cases = [
        ("16b SQ.nop",          [0x3CA0],                 "SQ.nop"),
        ("16b SC.mov a3,r3",    [0x0F33],                 "SC.mov a3,r3"),
        ("16b LS0.modr (real)", [0x5C10],                 "LS0.modr (r1)+#0x0"),
        ("32b LS1.pop (real)",  [0xB3EC, 0x49E6],         "LS1.pop{dw} modu2,?prs3"),
        ("48b SQ.call (real)",  [0xDB61, 0x0000, 0x000D],
         "SQ.call{t} 0x400,?pra0 || SC.cmps{eq} r5,#0x0,prs1"),
        ("48b SQ.ret (real)",   [0x3D08, 0x3C1F, 0x0304],
         "SQ.ret || SC.cmps{eq} r4,#0x6,prs0"),
        ("par 16b",             [0x3CA0, 0x0F33],         None),  # dos filas
    ]
    ok = True
    for name, parcels, expect in cases:
        rows = orc.disasm_parcels(parcels)
        got = [_norm(r[2]) for r in rows]
        if expect is None:
            passed = got[:2] == ["SQ.nop", "SC.mov a3,r3"]
        else:
            passed = bool(got) and got[0] == _norm(expect)
        ok &= passed
        print("[%s] %-22s -> %s" % ("PASS" if passed else "FAIL", name, got))
    # 32-bit: el modelo de bytes debe reportar el valor combinado
    r = orc.disasm_word32(0xA03C330F)
    passed32 = r is not None and r[1] == "A03C330F"
    ok &= passed32
    print("[%s] %-22s -> %s" % ("PASS" if passed32 else "FAIL",
                                 "word32 code=A03C330F", r))
    print("\n%s" % ("TODO OK" if ok else "FALLOS"))
    return 0 if ok else 1


def cmd_parcels(args):
    orc = OracleT32()
    parcels = [int(x, 0) for x in args.parcels]
    for addr, code, text in orc.disasm_parcels(parcels):
        print("P:%08X  %-8s  %s" % (addr, code, text))
    return 0


def cmd_word32(args):
    orc = OracleT32()
    r = orc.disasm_word32(int(args.word32, 0))
    if r is None:
        print("(sin salida)")
        return 1
    print("P:%08X  %-8s  %s" % r)
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--selftest", action="store_true", help="corre los casos conocidos")
    ap.add_argument("--parcels", nargs="+", metavar="HEX",
                    help="desensambla parcels de 16 bits (ej. 0x3CA0 0x0F33)")
    ap.add_argument("--word32", metavar="HEX",
                    help="desensambla una instruccion de 32 bits (ej. 0xA03C330F)")
    args = ap.parse_args(argv)
    if args.selftest:
        return cmd_selftest(args)
    if args.parcels:
        return cmd_parcels(args)
    if args.word32:
        return cmd_word32(args)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""
mac_trace.py -- Arnes de EJECUCION en el ISS CEVA-X1622 de TRACE32.

Complementa al oraculo de desensamblado (asm_oracle.py): en vez de solo decodificar
una instruccion, la EJECUTA en el simulador para observar su efecto (que acumulador
cambia, formato Q, ancho, saturacion). Es la via para validar la SEMANTICA de la
matematica MAC del kernel MRC -- offline, sin gafas -- antes de darla por correcta.
Ver docs/temas/DSP_CEVA_AUTHORING.md sec 5.1 (encoding MAC ya resuelto; falta
semantica).

Reutiliza el descubrimiento de TRACE32 y el modelo de bytes de asm_oracle.OracleT32
(imagenes little-endian -> fetch big-endian; se byte-swapea al cargar). Genera un
.cmm a medida en un dir temporal y corre t32mceva.exe headless.

Modos:
  - descubrir registros: vuelca la ventana Register del ISS a fichero, para fijar los
    NOMBRES reales de los registros del puerto CEVA (acumuladores, generales, PC).
  - trazar: fija registros (Register.Set), ejecuta N Step y vuelca los valores pedidos.

CLI:
    python -I mac_trace.py --discover-regs
    python -I mac_trace.py --exec 0x88000210 --set A0=0 A1=0x20000 A2=7 \
                           --steps 1 --dump PC A0 A1 A2

Entorno: CEVA_T32_ROOT (def. D:\\repo\\CEVA\\TRACE32\\files), igual que asm_oracle.
"""
import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
# python -I no antepone el dir del script; lo reponemos para importar el hermano.
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from asm_oracle import OracleT32, OracleError, _rmtree_quiet  # noqa: E402


class MacTracer:
    def __init__(self, t32_root=None, cpu="CEVA-X1622", loadaddr=0x1000):
        # Reutiliza el descubrimiento de t32/config de OracleT32, sin su .cmm de disasm.
        self.orc = OracleT32(t32_root=t32_root, cpu=cpu, loadaddr=loadaddr)
        self.cpu = cpu
        self.loadaddr = loadaddr

    def _run_cmm(self, body_lines, parcels=None):
        """Monta un .cmm (boot + carga opcional + body) y lo corre. Devuelve el texto
        del fichero de salida que el body escribe en &out (ruta baked)."""
        workdir = tempfile.mkdtemp(prefix="mac_trace_")
        try:
            cfg = self.orc._fill_config(workdir)
            outp = os.path.join(workdir, "out.txt")
            load = ""
            if parcels is not None:
                binp = os.path.join(workdir, "code.bin")
                open(binp, "wb").write(OracleT32.parcels_to_be_bytes(parcels))
                load = ('Data.LOAD.Binary "%s" P:0x%X /NoClear\n'
                        % (binp.replace("\\", "/"), self.loadaddr))
            cmm = os.path.join(workdir, "run.cmm")
            text = (
                "; generado por mac_trace.py\n"
                "ON ERROR GOSUB\n"
                "(\n"
                '  OPEN #1 "%s" /Create\n' % outp.replace("\\", "/")
                + '  WRITE #1 "ERROR en PRACTICE"\n'
                "  CLOSE #1\n"
                "  QUIT\n"
                ")\n"
                "SYStem.RESet\n"
                "SYStem.CPU %s\n" % self.cpu
                + "SYStem.Up\n"
                + load
                + "\n".join(body_lines).replace("__OUT__", outp.replace("\\", "/"))
                + "\nQUIT\n"
            )
            open(cmm, "w", encoding="utf-8").write(text)
            args = [self.orc.exe, "-c", cfg, "-s", cmm]
            proc = subprocess.run(args, capture_output=True, text=True, timeout=180)
            if not os.path.isfile(outp):
                raise OracleError("TRACE32 no genero salida (rc=%s)\nstdout:\n%s"
                                  % (proc.returncode, (proc.stdout or "")[-800:]))
            return open(outp, "r", encoding="utf-8", errors="replace").read()
        finally:
            _rmtree_quiet(workdir)

    def discover_regs(self):
        """Vuelca la ventana Register del ISS (nombres reales de registro)."""
        body = [
            'PRinTer.FILE "__OUT__" ASCIIE',
            "WinPrint.Register.view",
        ]
        return self._run_cmm(body, parcels=[0x3CA0, 0x3CA0])  # 2 NOP de relleno

    def exec_trace(self, parcels, regset, steps, dumps):
        """Fija regset, ejecuta `steps` Step y vuelca los registros `dumps`."""
        body = ["Register.Set PC 0x%X" % self.loadaddr]
        for name, val in regset:
            body.append("Register.Set %s 0x%X" % (name, val))
        for _ in range(max(1, steps)):
            body.append("Step")
        body.append('OPEN #1 "__OUT__" /Create')
        body.append('WRITE #1 "pc=" Register(PC)')
        for name in dumps:
            body.append('WRITE #1 "%s=" Register(%s)' % (name, name))
        body.append("CLOSE #1")
        return self._run_cmm(body, parcels=parcels)


def _parse_set(items):
    out = []
    for it in items or []:
        k, _, v = it.partition("=")
        out.append((k.strip(), int(v, 0)))
    return out


def cmd_discover(_args):
    t = MacTracer()
    print(t.discover_regs())
    return 0


def cmd_exec(args):
    t = MacTracer()
    parcels = OracleT32.word32_to_parcels(int(args.exec, 0)) + [0x3CA0, 0x3CA0]
    txt = t.exec_trace(parcels, _parse_set(args.set), args.steps, args.dump or [])
    print(txt)
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--discover-regs", action="store_true",
                    help="vuelca la ventana Register del ISS (nombres de registro)")
    ap.add_argument("--exec", metavar="WORD32",
                    help="instruccion de 32 bits a ejecutar (ej. 0x88000210)")
    ap.add_argument("--set", nargs="+", metavar="REG=VAL",
                    help="valores iniciales de registro (ej. A0=0 A1=0x20000)")
    ap.add_argument("--steps", type=int, default=1, help="numero de Step")
    ap.add_argument("--dump", nargs="+", metavar="REG", help="registros a volcar")
    args = ap.parse_args(argv)
    if args.discover_regs:
        return cmd_discover(args)
    if args.exec:
        return cmd_exec(args)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())

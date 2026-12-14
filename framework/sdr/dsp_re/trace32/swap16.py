#!/usr/bin/env python3
"""
swap16.py — byte-swap de 16 bits para alimentar el ISS CEVA-X1622 de TRACE32.

Nuestras imagenes del DSP almacenan los parcels de instruccion en little-endian
(bytes 'a0 3c' = 0x3CA0 = SQ.nop). El simulador CEVA-X1622 de TRACE32
(Data.LOAD.Binary) interpreta la memoria con el byte alto primero, asi que para
que TRACE32 desensamble correctamente hay que intercambiar cada par de bytes.

Validado 2026-12-12: sin swap, el nucleo del tercero sale 'undef 0xA03C'; con swap,
sale 'SQ.nop' + ops reales (A.M0.add/mpy/cmp, SQ.brr con target resuelto).

Uso:  python -I swap16.py <entrada.bin> <salida.bin>
Solo lectura sobre la entrada; escribe la salida byte-swapped.
"""
import sys


def main():
    if len(sys.argv) != 3:
        print("uso: swap16.py <entrada.bin> <salida.bin>", file=sys.stderr)
        return 2
    data = bytearray(open(sys.argv[1], "rb").read())
    n = len(data) & ~1
    for i in range(0, n, 2):
        data[i], data[i + 1] = data[i + 1], data[i]
    open(sys.argv[2], "wb").write(data)
    print("swapped %d bytes -> %s" % (len(data), sys.argv[2]))
    return 0


if __name__ == "__main__":
    sys.exit(main())

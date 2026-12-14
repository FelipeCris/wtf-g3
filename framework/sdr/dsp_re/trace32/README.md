# Desensamblado operando-preciso del DSP CEVA-X1622 con TRACE32 (ISS, offline)

Puente entre nuestras imágenes del DSP (`captures/dsp-plain-*/dsp_plain.bin`) y el
**simulador CEVA-X1622 de TRACE32 PowerView** (`t32mceva.exe`), para desensamblar a
nivel **operando-preciso** sin hardware. Complementa `../ceva_disasm.py` (tabla seewa):
la tabla da valores/mnemónicos; TRACE32 da operandos exactos, bundles VLIW reales y
targets de salto resueltos.

## Requisitos
- TRACE32 PowerView extraído (árbol portable) con `files\bin\windows64\t32mceva.exe`.
  Verificado con `R.2026.09.000196294`. Usar requiere la licencia/mantenimiento de
  Lauterbach del titular (el ISS arranca en modo simulador sin dongle).
- Python 3 (`-I`) para `swap16.py`.

## Hallazgo de endianness (importante)
Nuestras imágenes almacenan los parcels **little-endian** (bytes `a0 3c` = `0x3CA0` =
`SQ.nop`). El ISS de TRACE32 interpreta la memoria con el **byte alto primero**, así que
hay que **byte-swapear de 16 bits antes de cargar**. Sin swap, el núcleo del tercero sale
`undef 0xA03C`; con swap, sale `SQ.nop` + ops reales. (Esto **valida** `ceva_disasm.py`,
que lee LE: coincide con TRACE32 una vez corregido el swap.)

## Uso
```bash
# 1) byte-swap de la imagen
python -I swap16.py  /ruta/dsp_plain.bin  /ruta/ignorada/dsp_swapped.bin

# 2) config: copiar config.sim.t32 y sustituir __TRACE32_SYS__ (=.../files) y __TMP__
# 3) lanzar el ISS con el script (headless; abre y cierra solo con QUIT)
t32mceva.exe -c config.sim.t32 \
  -s disasm_dsp.cmm  <dsp_swapped.bin>  0x0  <start>  <len>  <out.lst>  CEVA-X1622
#   loadaddr=0x0  start/len en hex (len = bytes-1, p.ej. 0x2FF)
```
La salida `<out.lst>` es el desensamblado (columnas addr | code | mnemonic).
Guardar `.lst` y binarios swapped en carpeta **ignorada** (no al repo).

## Archivos
- `swap16.py` — byte-swap de 16 bits.
- `disasm_dsp.cmm` — script PRACTICE: carga el bin y vuelca `Data.List` a archivo.
- `config.sim.t32` — plantilla de config del simulador (PBI=SIM).

Ver `docs/temas/DSP_CEVA_TRACE32_SIM.md` para resultados y el contraste con `ceva_disasm.py`.

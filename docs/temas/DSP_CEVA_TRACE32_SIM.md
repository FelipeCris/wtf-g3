# Bitácora — Simulador CEVA-X1622 de TRACE32 aplicado al DSP del Sparrow2

> Frente delegado a subagente Fable 5.2 (fork). Objetivo: poner en marcha el ISS
> (simulador) CEVA-X1622 de TRACE32 PowerView para desensamblar **operando-preciso**
> nuestras imágenes del DSP descifradas, y contrastar con `framework/sdr/dsp_re/ceva_disasm.py`
> (tabla seewa). Contexto: [DSP_CEVA_TOOLKIT](DSP_CEVA_TOOLKIT.md) (toolkit + descarga verificada).
> Todo **offline**, sin tocar hardware. Firmware DJI / binarios / árbol TRACE32: NO al repo.

## Insumos
- TRACE32 extraído (ignorado, fuera del repo): `<CEVA_ROOT>\TRACE32\files\bin\windows64\t32mceva.exe`
  (`R.2026.09.000196294`, MD5 del `.7z` verificado en [DSP_CEVA_TOOLKIT](DSP_CEVA_TOOLKIT.md) H8).
- DSP descifrados: `captures/dsp-plain-{stock,alt}-predsp/dsp_plain.bin`.
- Scripts nuevos (repo): `framework/sdr/dsp_re/trace32/{swap16.py,disasm_dsp.cmm,config.sim.t32,README.md}`.

## Hallazgos

### ✅ Hallazgo 1 (2026-12-12): el ISS CEVA-X1622 arranca en modo simulador SIN licencia/hardware
Config `PBI=SIM` + script PRACTICE (`SYStem.CPU CEVA-X1622` → `SYStem.Up`). `t32mceva.exe -c cfg -s script.cmm`
corre headless (abre y cierra con `QUIT`), exit 0, `SYStem.Up` OK (escribió "OK SYStem.Up CEVA-X1622 (sim)").
No hubo muro de licencia para el simulador. ⇒ **se puede desensamblar/simular offline**.

### ✅✅ Hallazgo 2 (2026-12-12): endianness — hay que BYTE-SWAPEAR de 16 bits para TRACE32
Al cargar el binario crudo con `Data.LOAD.Binary ... P:0x0`, el núcleo del tercero (`0x3bc40`, bytes
`a0 3c` repetidos) salía **`undef 0xA03C`** (basura). Experimento decisivo: con el binario **byte-swapped**
(cada par de bytes), la MISMA región sale **`SQ.nop`** (padding) + **ops reales**:
`SQ.brr{t} 0x3CC4A`, `A.M0.add{cf} a0,a10,a12`, `A.M0.cmp{dw,u,eq} a5,#0x24`, `A.S.mov r3,a0`,
`LS0.ld{dw} [#0x1E],c2`. ⇒ Los parcels del DSP son **little-endian** (`a0 3c` = `0x3CA0` = `SQ.nop`); el ISS
de TRACE32 interpreta la memoria con el byte alto primero. Herramienta: `trace32/swap16.py`.

### ✅✅ Hallazgo 3 (2026-12-12): TRACE32 VALIDA `ceva_disasm.py` (la tabla seewa era correcta) y lo supera en operandos
Contraste en el runtime stock `0x500` (binario swapped), TRACE32 vs `ceva_disasm.py`:
| addr | ceva_disasm.py (tabla) | TRACE32 ISS (operando-preciso) |
|---|---|---|
| 0x500 | `LS0.modr (r1)+#0x0` | `LS0.modr (r1)+#0x0` ✅ igual |
| 0x50A | `LS0.pushd{2dw} r7,g0` | `LS0.pushd{2dw} r7,g0` ✅ (prólogo) |
| 0x50C | `SQ.call{t} 0x400 \|\| SC.cmps…` | `SQ.call{t} 0x400 \|\| SC.cmps{eq} r5,#0x0,prs1` ✅ |
| 0x51C | `SQ.ret` | `SQ.ret \|\| SC.cmps{eq} r4,#0x6,prs0` ✅ (epílogo) |
| 0x516 | `LS0.ld{b} (r0)+#-0x14,r3h` (aprox) | `LS0.ld{b} (r2)+#0xFFFFFFEC,r3h` (registro/inmediato exactos) |
- ⇒ El **valor/ISA** que decodifica `ceva_disasm.py` (lectura LE) es **CORRECTO**: coincide con TRACE32 tras el
  swap. La "disasm coherente" de [DSP_CEVA_TOOLKIT](DSP_CEVA_TOOLKIT.md) H3–4 **queda confirmada**, no refutada.
- **TRACE32 aporta lo que la tabla NO fija:** operandos exactos (registros reales `r2`,`a10`,`a5`; inmediatos
  con signo), **agrupación VLIW precisa** (dónde un parcel es 32-bit o multi-slot; `ceva_disasm` a veces partía
  mal, p.ej. `0xE01E8737` es un único token de 32-bit `undef`, no dos de 16-bit), y **targets de salto resueltos**.

### ✅ Hallazgo 4 (2026-12-12): el núcleo del tercero, operando-preciso, es DSP de señal (MAC/branch), ahora con operandos
Núcleo propio del tercero (`0x3bc40`, binario swapped) por TRACE32: padding `SQ.nop` + instrucciones reales de la
unidad MAC `A.M0`/`A.M1` (`A.M0.add{cf}`, `A.M0.cmp`, `A.M0.mpy`…), `SQ.brr{t/ds2}` con targets concretos,
`LS0/LS1.ld/st`. Confirma la caracterización previa (filtrado/correlación) **con registros e inmediatos reales**
(p.ej. `A.M0.add{cf} a0,a10,a12`, no el degenerado `a0,a0,a0` que daba la tabla). Reconstruir el algoritmo exacto
(taps, coeficientes, recuentos de bucle `bkrep`) ahora es viable con este desensamblado + ejecución/traza en el ISS.

## Estado / pendiente
✅ **Re-validado 2026-12-13 (coordinador):** reejecutado el flujo ISS sobre el runtime stock
`0x500++0x1FF` (binario byte-swapped); exit 0, salida operando-precisa **idéntica** a la del
Hallazgo 3 (`LS0.modr (r1)+#0x0` @0x500, `LS0.pushd{2dw} r7,g0` @0x50A,
`SQ.call{t} 0x400 || SC.cmps{eq} r5,#0x0,prs1` @0x50C, `SQ.ret` @0x51C). ⇒ El flujo es
reproducible y la **precisión de operandos de 32 bits está disponible YA** para la autoría del
Frente 2 (escribir nuestra cadena MRC+FM): 16 bits exactos con `ceva_asm.py`, 32/48 bits por el
**oráculo de disasm** `asm_oracle.py` (TRACE32 no tiene ensamblador en línea: `Data.Assemble` es
inerte en el puerto CEVA — ver `DSP_CEVA_AUTHORING.md` §7). Ver `DSP_MOD_FUNDAMENTO.md` §3 y `DSP_FIRMWARE_FORGE.md`.
✅ ISS operativo offline; flujo reproducible (`trace32/README.md`). ✅ `ceva_disasm.py` validado por TRACE32.
🟡 Pendiente (si Felipe quiere): trazar en el ISS los bucles del núcleo del tercero para leer coeficientes/orden
de filtro y contrastar la cadena FM→CVBS contra nuestra vía M7. Nota de rumbo (sin cambio): la vía productiva
sigue siendo el demod en el M7; esto es conocimiento de confirmación + herramienta.

## Commits
| Hash | Asunto |
|---|---|
| `6a637d7` | docs(dsp-ceva): ISS TRACE32 CEVA-X1622 operativo; valida ceva_disasm.py; endianness swap |

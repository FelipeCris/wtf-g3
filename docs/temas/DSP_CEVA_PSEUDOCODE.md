# Bitácora — Hacia pseudocódigo del DSP del tercero y viabilidad de ensamblar/forjar un .img

> Frente delegado a subagente Fable 5.2 (fork). Objetivo: con el ISS CEVA-X1622 de TRACE32
> (ver [DSP_CEVA_TRACE32_SIM](DSP_CEVA_TRACE32_SIM.md)) y la tabla seewa
> ([DSP_CEVA_TOOLKIT](DSP_CEVA_TOOLKIT.md)), avanzar hacia **pseudocódigo** de la cadena FM→CVBS,
> **extraer coeficientes**, y evaluar la viabilidad de **ensamblar** y **forjar un .img propio**.
> Todo OFFLINE. Firmware DJI / `.lst` / árbol TRACE32: NO al repo.

## Insumos y método
- DSP tercero descifrado: `captures/dsp-plain-alt-predsp/dsp_plain.bin` (368640 B). Stock de ref:
  `captures/dsp-plain-stock-predsp/dsp_plain.bin`.
- Desensamblado operando-preciso: TRACE32 ISS (`disasm_dsp.cmm` sobre binario byte-swapped). `.lst` en
  `captures/dsp-ceva-work/` (ignorado): `core.lst` (0x3bc40), `body7300.lst` (0x7300), `graft4ac40.lst` (0x4ac40).
- Datos: `framework/sdr/dsp_re/extract_dsp_tables.py` (int16 LE directo).

## Hallazgos

### ✅ Hallazgo 1 (2026-12-12): el "blob de 16 KB en 0x4e000" NO es una tabla — es CÓDIGO del injerto DJI (RTK/sync)
La zona `0x4a000–0x52000` (entropía 7.0–7.8) tiene strings internos de DJI que la identifican como **PHY de
dron**, no vídeo: `algo_sync_prsch_peak_search`, `AlgoSyncRtkBchRsSymbDet`, `RTK BEACON SYNC`, `ALGO_ICS_FOE`,
`wrong ifft size`, `dagc factor error`, `CP/L1C M7 Crash`, `Not Support DL 5M Sync`. ⇒ El injerto denso es
**código de sincronización/RTK de DJI lifteado verbatim** (coincide con [DSP_ISA_RE](DSP_ISA_RE.md) H13–16, wa520),
no coeficientes. Corrige el "blob float32/estructura no determinada" que quedaba abierto.

### ✅ Hallazgo 2 (2026-12-12): la "LUT de 449/557 int16" es una ventana de DJI (está también en el STOCK), no del tercero
- Rampa monótona en `0x51da0`: **557 valores de 12340 → 0**, paso medio −22 ([-26..-16]), **casi lineal
  (rms/A = 3.6%)**, ligeramente convexa (no coseno/Hann). CSV: `extract_dsp_tables.py` → `captures/.../ramp_lut.csv`.
- **La misma rampa aparece en el `dsp_plain` STOCK** (`0x36652`: 12585,12569,…). ⇒ es una **tabla de DJI**
  (ventana de correlación/sync, dado el contexto RTK), **no autoría del tercero ni específica de vídeo**.
- ⇒ **No hay tablas de coeficientes propias del tercero que "levantar"** para un demod FM. La aportación del
  tercero es **código** (no un banco de coeficientes nuevo). ❌ descarta la vía "copiar sus coeficientes".

### ✅ Hallazgo 3 (2026-12-12): dónde está el cómputo — en el body del tercero y el injerto DJI, no en el núcleo hand-asm
Densidad de ops por región (TRACE32, operando-preciso):
| Región | MAC (mac3/mad/mpy) | bkrep (bucles HW) | Carácter |
|---|---|---|---|
| núcleo hand-asm `0x3bc40` | ~49 | 18 | **disperso, branch-pesado** (645 `SQ.brr`, 296 `M0.cmp`): control/glue |
| body tercero `0x7300` | 14 | **59** | bucles de streaming/filtrado (código del tercero) |
| injerto DJI `0x4ac40` | 85 | **109** | DSP pesado de DJI (RTK/sync, verbatim) |
- **Bundles VLIW de streaming de 4 lanes** en el body, p.ej. `0x748C`:
  `LS1.ld{4dw} (r0)+s1,a12,b12,c12,d12 || SQ.bkrep #0x2,0x750C || LS1.st{4w} a1h..a4h,(g0+#-0x28)`
  — carga 4 doublewords con auto-incremento y almacena 4 words en bucle. **Encaja con procesar las 4 cadenas
  IQ intercaladas** ([[iq-tap-rxdfe-2-cadenas]]). 🟡 (patrón consistente; no probado end-to-end).

### 🟡 Hallazgo 4 (2026-12-12): límites del desensamblado para reconstruir el algoritmo
- **VLIW + offset arbitrario = desincronización.** Desde un `start` que no es una entrada real, TRACE32 decodea
  mitad de bundle: aparecen `undef` y auto-saltos (`SQ.brr{t} 0x7A16` en `0x7A16`) que son **artefactos de
  alineación**, no código. Un desensamblado fiable exige **seguir el flujo de control desde entradas reales**
  (no lineal), y los bundles son de longitud variable.
- **Direcciones y coeficientes van por registro** (punteros puestos por DMA/runtime): no hay literales
  `0x73200000` en el código. Resolverlos exige **traza dinámica con IQ real**, que el ISS **no** puede dar sin
  modelar los periféricos del Sparrow2 (RXDFE/DMA/SHARERAM). El ISS arranca y desensambla, pero **no** ejecuta
  la cadena con entrada real.
- ⇒ **Pseudocódigo exacto instrucción-a-instrucción = no alcanzable** solo con esto; sí el **pseudocódigo
  estructural** (abajo).

### ✅ Hallazgo 5 (2026-12-12): pseudocódigo ESTRUCTURAL (✅confirmado por disasm / 🟡inferido)
```
// Cadena del tercero (visión estructural, no byte-exacta)
entrada:  anillo IQ del RXDFE (4 lanes intercaladas [A_I,A_Q,B_I,B_Q])   // 🟡 por el patrón 4-lane
nucleo_handasm(0x3bc40):                                                  // ✅ control disperso
    maquina de estados / dispatch (muchos SQ.brr + M0.cmp), poco computo
    llama a rutinas en 0x1400 / 0x2C00 (entradas de runtime/libreria)     // ✅ SQ.call repetidos
body_tercero(0x7300):                                                     // ✅ 59 bkrep
    bucles de streaming de 4 lanes (LS1.ld{4dw} a12,b12,c12,d12 || bkrep || LS1.st{4w})
    + MAC dispersos (A.M0/A.M1.mac3/mad) = filtrado/combinación           // ✅ ops presentes
injerto_DJI(0x4ac40):                                                     // ✅ 109 bkrep + strings RTK
    primitivas de sincronización/RTK de DJI (FFT/correlación, de-AGC)     // ✅ por strings AlgoSync/ICS/RTK
salida:   // 🟡 no identificada estáticamente (buffer de luma/croma/CVBS por registro)
```
**Lectura honesta:** el tercero **no escribió un demod FM/CVBS limpio y aislado**; **cablea primitivas de DSP
de DJI** (sync/correlación/AGC del injerto) con glue propio (núcleo hand-asm + body) y streaming de 4 lanes.
Qué tramo produce exactamente luma/croma/CVBS **no** se aísla estáticamente.

### 🟡 Hallazgo 6 (2026-12-12): ensamblar — `Data.Assemble` de TRACE32 no tomó efecto aquí
- Probado `Data.Assemble P:0x1000 SQ.nop` + relectura: la memoria quedó en `0x0000` (no ensambló). ⇒ el
  ensamblador en línea CEVA de TRACE32 **no está operativo** en esta extracción (probable dependencia del
  componente ensamblador del **CEVA ToolBox**, que **no** tenemos). No confirmado el motivo; queda como ❌ vía directa.
- **Vía viable de ensamblador propio:** **invertir la tabla seewa**. El espacio de 16 bits es una biyección
  completa (`insn_16.txt`, 65536 entradas) ⇒ ensamblador 16-bit por lookup inverso es directo. El de 32 bits
  está **muestreado a 0x100** ⇒ requiere reversar los campos de operando (más trabajo, subconjunto). Factible
  para un subconjunto de instrucciones, no trivial para todo el ISA.

### 📋 Hallazgo 7 (2026-12-12): ruta hacia un .img propio (PLAN, no ejecutado) y veredicto
Qué faltaría para un `.img` del DSP **propio** (sin usar el del tercero):
1. **Ensamblador CEVA-X1622** (invertir seewa, H6) — parcial/subconjunto hoy.
2. **Escribir el demod en asm CEVA** (o compilar con el CEVA ToolBox, que no tenemos) — **enorme**: reimplementar
   la cadena en VLIW a mano.
3. **Empaquetar** en el contenedor del módem (cabecera + tabla de comandos de copia — formato ya documentado en
   [DSP_ISA_RE](DSP_ISA_RE.md) H11/A).
4. **Cifrar** con el chip como oráculo (keystream, documentado en [[tercero-analogico-dsp-propio]] / SEALED_OBJECT_RE).
5. **Cargar** con el bypass de firma de la LK (documentado, `Invoke-AltModemBringup -VerifyBypass`).
- **Veredicto:** cada paso está **mapeado**, pero (2) es desproporcionado y el resultado **no es publicable**
  (firmware DJI-derivado + VLIW propio enorme). **El valor real NO es el .img**: es **portar el algoritmo a la
  vía M7** (`framework/sdr/fm_*`), que ya está avanzada y es publicable. El .img propio queda como **plan
  documentado**, no como camino recomendado.

## Respuesta directa a "¿qué falta?"
- **Pseudocódigo:** tenemos el **estructural** (H5). El **exacto** falta porque exige (a) desensamblado
  siguiendo el flujo desde entradas reales (no lineal, VLIW) y (b) **traza dinámica con IQ real** que el ISS no
  modela (periféricos Sparrow2). Además buena parte del cómputo es **código de DJI** (RTK/sync), no del tercero.
- **Ensamblar:** no con `Data.Assemble` tal cual (falta el ensamblador del ToolBox); **sí** por inversión de la
  tabla seewa (16-bit directo; 32-bit parcial).
- **.img propio:** técnicamente mapeado (H7) pero desproporcionado y no publicable; **se recomienda portar
  algoritmo+estructura a la vía M7** en vez de forjar un .img.

## Estado / pendiente
✅ Tablas de datos caracterizadas (son de DJI). ✅ Cómputo localizado (body/injerto, no núcleo). ✅ Pseudocódigo
estructural. 🟡 Pseudocódigo exacto y coeficientes del demod: requieren traza dinámica (modelar periféricos) o
análisis de flujo manual extenso — "no se pudo cerrar offline; se sugiere continuar con otro agente especialista"
si se decide perseguir el demod exacto. Rumbo sin cambio: la vía productiva/publicable es el demod en el M7.

## Commits
| Hash | Asunto |
|---|---|
| `c30992c` | docs(dsp-ceva): pseudocódigo estructural + LUT=DJI + viabilidad ensamblar/.img |

# DSP_RX_RECON — localizar la rutina RX / núcleo de proceso de señal del DSP

> Frente: sobre el **plaintext descifrado real** del DSP stock za530_pro (obtenido 2026‑12‑14 por
> el *freeze‑trick*, ver `DSP_FIRMWARE_FORGE.md` BREAKTHROUGH), localizar el **núcleo de proceso de
> señal / rutina RX** para fijar el punto de enganche del kernel MRC y el contrato de punteros IQ.
> Offline, cero riesgo de HW. Artefacto NO‑al‑repo: `captures/scratch/mintest/dsp_plain_real.bin`
> (255040 B, DSP descifrado; sha256 `f38f2329…`).

## Herramienta (versionada)

`framework/sdr/dsp_re/region_map.py` — mapa por ventana: entropía, %ceros, %int16 pequeños, y por
desensamblado (tabla seewa) densidad de MAC / load‑store / saltos / nop. Clasifica code vs
datos/coef/bss. Solo lectura. `python -I region_map.py --bin <dsp_plano.bin> --win 0x1000`.

## ✅ Mapa estructural del DSP (win 0x1000, 2026‑12‑14)

| Región | Tamaño | Naturaleza |
|---|---|---|
| `0x00000` | 0x20 | Cabecera copy‑table (`count=1`, `size=0x1000`) + tabla dispersa con marcadores `9aaX..1f` y `3ca0`(nop) |
| `0x00000–0x2c000` | ~180 KB | **CÓDIGO** CEVA (undef 1‑9%, densidad alta de load/store, bucles) |
| `0x2c000–0x31000` | ~20 KB | Sparse / BSS (bloques 75‑99% ceros intercalados) |
| `0x32000–0x36000` | ~16 KB | **DATOS/COEFICIENTES** (entropía 7.2–7.84, ~0‑7% ceros): tablas FIR candidatas |
| `0x36000–0x3e440` | ~34 KB | Mayormente BSS/ceros (padding; relleno del payload) |

- **Picos de densidad MAC/filtrado dentro del código:** `0x0d000`, `0x24000`, **`0x25000`** y `0x26000`
  muestran la mayor concentración de multiply‑accumulate + load/store + bucles HW (`SQ.bkrep lci0+1`,
  `SQ.modlci`). Son los **candidatos nº1 al núcleo de filtrado/proceso de señal** (donde el DSP
  consume el IQ). El kernel MRC se engancharía en/junto a esta zona.
- **Coeficientes (`0x32000–0x36000`):** entropía ~7.8 (casi aleatoria) con pocos ceros = tablas de
  taps (FIR) / LUT, no código. La rutina de filtrado los lee por puntero en runtime.

## 🟡 Limitación conocida (honesta): alineación del desensamblado

El desensamblado **lineal desde un offset arbitrario** se **desincroniza** (CEVA es VLIW de longitud
variable 16/32 b). Verificado: palabras marcadas `undef 0x872C…` en `0x25000` también dan `undef` en
el **oráculo TRACE32** ⇒ no son instrucciones de 32 b reales, son artefactos de desalineo. Por tanto:
- El **mapa de regiones** (entropía/ceros/densidad relativa) es **fiable**.
- El **detalle a nivel instrucción** exige **alinear desde entradas de función reales**. Siguiente
  paso: parsear la tabla de vectores/dispatch de `0x0` (entradas `9aaX..1f`) y/o seguir destinos de
  `call`/`br` para obtener límites de instrucción correctos, luego desensamblar las rutinas de
  `0x24000–0x26000` ya alineadas.

## ✅ Mapa funcional del DSP (string pool, 2026‑12‑14)

El pool de strings (`0x2eca0–0x3cxxx`) contiene asserts de log que **embeben el nombre de su
función**. Confirma que el DSP es el **baseband OFDM OcuSync** (RTOS "L1os"). Módulos identificados
(ruta `captures/scratch/mintest/dsp_plain_real.bin`, offsets del string):

| Offset | String (recortado) | Módulo / etapa RX |
|---|---|---|
| `0x2f0fc` | `wrong ifft size` | IFFT/FFT |
| `0x2f124` | `algo_sync_prsch_peak_search vloop_cnt error` | **Sync**: búsqueda de pico PRSCH |
| `0x2f154` | `algo_sync_prsch_coarse_timing u16_n_cross_mpy` | Sync: coarse timing (correlación cruzada) |
| `0x2f1c0` | `AlgoSyncRtkBchRsSymbDet u16_n_abs error` | **Symbol detection** (BCH/RS) |
| `0x2f25c` | `dagc factor error` | **DAGC** (control de ganancia digital) |
| `0x2f36c` | `… ALGO_ICS_INITIAL_MODE in ALGO_ICS_FOE` | **FOE** (frequency offset est.) |
| `0x2f3f4` | `… in ALGO_ICS_COARSE_TIMING` | ICS coarse timing |
| `0x2f43c` | `RTK BEACON SYNC STATUS ERR` | RTK beacon sync |
| `0x2f624` | `u16_index4pi IN AlgoSyncBinComp` | BinComp (combinación en frecuencia) |
| `0x2f650` | `algo_conj_len16x_in_place loop_cnt error` | **Conjugado complejo** (núcleo de correlación/matched) |
| `0x2fa68` | `subc_num and ss_ind not match` | **Spatial‑stream / subcarrier** — locus de diversidad/MRC |
| `0x2faa8` | `ERROR u8_bandwidth in AlgoPuxchRsCheck` | **Chan‑est / RS** (PUxCH reference signal) |
| `0x2fad0` | `ERROR u8_bw_ind in AlgoSyncRsCheck` | Chan‑est / RS (sync) |
| `0x2faf4` | `ERROR u8_bandwidth in AlgoSrsRsCheck` | Chan‑est / RS (SRS sounding) |
| `0x2fc2c` | `Receive MSG_L1_DSP_WIFI_DATA_CALC_REQ: u8_beacon_type, u32_uav_phy_id, u32_timestamp, u16_payload_len_byte` | **Contrato IPC de entrada** (el L1 pide cálculo al DSP) |

**Lectura para el MRC:** no hay string literal `mrc`/`div`/`comb`. La **combinación de diversidad
vive en la etapa spatial‑stream** (`ss_ind` en `0x2fa75`; assert `subc_num and ss_ind not match`) y
en chan‑est/RS (`AlgoSyncRsCheck`/`AlgoPuxchRsCheck`/`AlgoSrsRsCheck`) + `AlgoSyncBinComp`
(combinación). El combinador MRC de 2 cadenas se engancha ahí: tras symbol‑detection + chan‑est, por
`ss_ind`, consumiendo el IQ de las 2 cadenas. `algo_conj_len16x_in_place` es el primitivo de
correlación compleja que alimenta esa cadena.

**Contrato IPC confirmado:** el DSP **no** auto‑arranca el procesado; recibe `MSG_L1_DSP_WIFI_DATA_CALC_REQ`
del M7 (L1) con `{u8_beacon_type, u32_uav_phy_id, u32_timestamp, u16_payload_len_byte}`. El punto de
enganche limpio del kernel propio es **a la recepción de ese mensaje** (o del resultado que el DSP
devuelve), no reescribiendo el bucle interno.

## ✅ Modelo de direccionamiento (2026‑12‑14)

Descubierto al buscar xrefs: las constantes de 32 b con BASE=`0x73200000` **no** aparecen (0 hits);
con **BASE=0** sí (40 words caen en el pool). ⇒ El DSP direcciona `.rodata` por **offset relativo a
la base de carga** (base 0 del payload), no por dirección runtime absoluta. Además, los offsets de
string exactos **no** aparecen como constante contigua de 32 b alineada ⇒ CEVA carga la dirección en
**dos mitades (hi/lo immediate)** dentro del bundle VLIW; por eso una búsqueda de 32 b del offset
exacto da `NONE`. Sí hay operandos de 32 b embebidos que apuntan a medio‑string (p.ej. `0x2f3b4`
"…dsch sync type" referenciado desde `0x1580/0x1594/0x1694/0x24e8`, en zona de código). Implicación:
resolver xrefs exige el **desensamblador alineado** que reconozca la pareja de inmediatos, no un
`memmem` de la constante.

## ✅ Estructura de entrada (desensamblado real con `ceva_disasm.py`, 2026‑12‑14)

`ceva_disasm.py` (tablas seewa‑eks) desensambla el firmware a nivel mnemónico y resuelve bien la
distinción parcel 16/32 b. Corriendo desde `0x28`:

- **El bloque `0x0–0x1000` NO es código denso: es la tabla de vectores/dispatch** (coincide con el
  header copy‑table `count=1, size=0x1000`, bytes `01 00 00 00 / 00 10 00 00`). Contiene **49
  branch‑stubs** `SQ.brr` (parcel `0x9aXX`), rellenados con ceros entre slots (los `0000` se
  desensamblan como `SC.cmps r0,#0,prs0` = padding, no instrucciones reales).
- La **mayoría de vectores tienen `imm=0000`** (stubs sin usar / trap). Unos pocos llevan
  desplazamiento de 32 b a handlers reales: `0x2ee` (`imm=3943`), `0xdf2` (`imm=8438`),
  `0xf48` (`imm=c737`), `0xf4e` (`imm=021e`). Esos destinos `brr` son las **primeras entradas de
  función reales**.
- ⇒ El **código de funciones real empieza más allá de `0x1000`** (consistente con el mapa: cuerpo de
  código `0x1000–0x2c000`); las entradas se alcanzan por los destinos `brr` de la tabla.

## Pendiente (siguiente)

1. **Desensamblado alineado desde entradas de función** (tarea de especialista RE con el disasm CEVA,
   usando el módem como oráculo): decodificar los destinos `brr` de la tabla de vectores `0x0–0x1000`
   (requiere la semántica de desplazamiento `brr` — base relativa + escala) para obtener las entradas
   reales, luego walk de `call`/`br` reconociendo la carga hi/lo de offsets `.rodata` para mapear cada
   assert a su función. No se pudo resolver xrefs con `memmem` de 32 b (base‑0 + inmediato partido);
   se sugiere continuar con otro agente especialista (REA/Qwen + `ceva_disasm`).
2. Desensamblar alineado la cadena spatial‑stream / `AlgoSyncBinComp` / `AlgoSync*RsCheck`
   (candidatos reales al combining) y `0x24000–0x26000` (picos MAC) → confirmar el bucle de
   combinación de 2 cadenas.
3. Localizar en runtime el puntero al buffer IQ (`0x73200000`, SHARERAM+0x200000) y el contrato de
   punteros que entra a la rutina de `MSG_L1_DSP_WIFI_DATA_CALC_REQ`.
4. (Con Felipe / VTX) paso de ejecución del DSP forjado.

## Commits

| Hash | Asunto |
|---|---|
| c6c2077 | feat(dsp): region_map.py + recon estructural del DSP descifrado (code/coef/bss, picos MAC) |
| 982b1f0 | docs(dsp): mapa funcional del DSP (OcuSync baseband) + modelo de direccionamiento |
| b4738e1 | docs(dsp): sin vector table en 0x0; codigo arranca en 0x28 (walk de CF) |
| 3c5c41a | docs(dsp): 0x0-0x1000 es tabla de vectores (49 brr-stubs), no codigo |

# Firmware STOCK del módem Sparrow2 — formato IM*H, mapa de componentes y ¿modo analógico?

Bitácora del frente. Alcance: G3 `e3t_zv902`, fw `01.00.1600`, build `38460`.
Rama de trabajo: worktree `research/stock-modem-fw` (`worktree-agent-a9be38969372dcb33`).

**Procedencia de la evidencia.** Imágenes stock del módem en el volcado local **solo
lectura** `captures/full-dump-20261204-160932/system/vendor/modem_firmware/sparrow2/`
(no se modifica nada dentro de `captures/`). No se suben al repositorio las imágenes ni
fragmentos binarios: solo offsets, tamaños, checksums de cabecera, direcciones de carga,
entropía y conclusiones. El decodificador de cabecera va a git sin datos embebidos:
`scripts/sparrow2_imh_inspect.py` (pasa `--selftest` sin necesitar el volcado).

**Convención:** ✅ confirmado (con ruta/offset) · 🟡 hipótesis/parcial · ❌ descartado.

---

## 0. TL;DR (leer primero)

- ✅ **Las imágenes del módem (`ap/cp/dsp/l1c/scp.img`, `bootarea.img`) están CIFRADAS**
  (DJI `IM*H` v2 + `PRAK`+`TBIE`). Entropía del payload **~7,95 bits/byte de media** en
  todas. **No** se pueden desensamblar, ni extraer cadenas, ni buscar rutinas/tablas
  offline con este volcado. **Corrige** la afirmación de
  `SEALED_OBJECT_RE.md` de que «estos archivos stock no están
  cifrados y se pueden analizar»: su cabecera es legible, su contenido no.
- ✅ **Lo que SÍ se puede leer en claro:** la **cabecera `IM*H`** de cada imagen (tipo,
  versión, fecha, direcciones de carga, checksum del texto plano, tabla de secciones) y
  las **tablas `SDRH`** (`rf_nvram/cp_nvram/pwr/ipc/amt/share_info.bin`), que son volcados
  de registros/NVRAM de baja entropía (no cifrados).
- ✅ **Mapa de componentes por dirección de carga** (de la tabla de secciones, §2).
- ✅ **Las diferencias por dron son reales (no solo re-cifrado):** `cksum_plain` (checksum
  del texto plano) difiere entre drones ⇒ el firmware del módem es **genuinamente distinto
  por dron**, no la misma imagen con otro nonce. `universal` es el más nuevo y el único con
  un **tercer segmento L1C** (`L1C3`).
- ✅/❌ **¿Hay un modo analógico (FM-CVBS) activable en stock desde el AP? No hay evidencia
  de ello, y no es demostrable offline** porque el DSP/L1C stock está cifrado. La evidencia
  convergente (RE previa + terceros) apunta a que el stock **no** expone una salida
  analógica: su RX entrega **I/Q del RXDFE**, y tanto el framework de terceros como OpenDJI/
  AnalG3N y nuestra cadena **demodulan fuera del stock** (el tercero incluso **reemplaza**
  el firmware del módem). Ver §4.
- ✅ **Recomendación:** el camino más barato **no** es (a) activar un modo stock. Es la
  combinación ya identificada por los otros frentes: FM-S8/demod cerca de la radio (M7 o
  A53), no un modo oculto del firmware de fábrica. Ver §5.

---

## 1. Formato de cabecera IM*H v2 (verificado byte a byte)

Decodificado con `scripts/sparrow2_imh_inspect.py` y contrastado con la tabla previa de
[`PROTOCOLOS_Y_FORMATOS_BINARIOS.md`](PROTOCOLOS_Y_FORMATOS_BINARIOS.md) §4. **Todos los
enteros son little-endian.** Campos nuevos/afinados respecto a esa tabla: `0x90` (dirección
de carga), `0x9C` (nº de chunks) y la **tabla de secciones** en `0xC0` con `addr` de 64 bits.

| Offset | Tam | Campo | Detalle (evidencia: imágenes `za530_pro`) |
|---|---|---|---|
| `0x00` | 4 | `magic` | `49 4D 2A 48` = "IM\*H" |
| `0x04` | 4 | `header_ver` | `2` |
| `0x08` | 4 | `total_size` | tamaño exacto del archivo (p.ej. ap=317344) |
| `0x0C` | 4 | `reserved` | `0x00810000` (bootarea `0x00810000`; bit 0x81) |
| `0x10` | 4 | `header_size` | `0xE0` (1 chunk) o `0x100` (2 chunks: cabecera `0xC0` + tabla) |
| `0x14` | 4 | `signature_size` | `0x180` (384 B) |
| `0x18` | 4 | `payload_size` | tamaño del payload cifrado `[payload_start, EOF)` |
| `0x1C` | 4 | `target_size` | == `total_size` |
| `0x20` | 4 | `flags` | `0` |
| `0x24` | 4 | `auth_alg` | `0x00000003` (ap/cp/dsp/l1c/scp) · `0x00040003` (bootarea) |
| `0x28` | 4 | `auth_id` | `"PRAK"` (autenticación/firma) |
| `0x2C` | 4 | `enc_id` | **`"TBIE"`** en TODAS ⇒ payload cifrado |
| `0x30` | 16 | `wrapped_key` | no nulo (clave envuelta del cifrado TBIE) |
| `0x40` | 32 | `module_id` | ascii NUL-padded: `"ap"`,`"dsp"`,`"l1c"`,`"cp"`,`"scp"`,`"bootloader"` |
| `0x60` | 4 | `module_type` | `"TBLD"` (ap/cp/dsp/l1c/bootloader) · `"TSCP"` (scp) |
| `0x64` | 4 | `module_ver` | `0x00000000` (ap/dsp/l1c/cp) · `0x02030000` (scp) |
| `0x68` | 4 | `date_bcd` | AAAAMMDD, p.ej. `0x20260401` = 2026-04-01 (difiere por dron) |
| `0x6C` | 4 | `checksum_stored` | checksum del contenedor completo (cambia por build/nonce) |
| `0x90` | 4 | **`load_addr`** | dirección de carga del chunk[0] (= `chunks[0].addr`) |
| `0x94` | 4 | `(cero)` | |
| `0x98` | 4 | **`checksum_plain`** | checksum del **texto plano** (invariante entre builds; identifica la imagen descifrada). ap=`0xbc2e9631`, l1c=`0x4e891ef0` ✅ |
| `0x9C` | 4 | **`chunk_count`** | 1 (ap/dsp/scp), 2 (l1c/cp/bootarea), 3 (universal/l1c) |
| `0xA0` | 32 | `payload_sha256` | SHA-256 del payload **cifrado** `[payload_start, EOF)` |
| `0xC0` | 0x20·n | **tabla de secciones** | n entradas `chunk_entry` |
| `payload_start` | var | `payload` | **cifrado TBIE** (`payload_start = header_size + signature_size`) |

**`chunk_entry` (0x20 B):** `tag` (4s, p.ej. `BLLK`/`L1C2`/`L1C3`/`BLM0`/`CP2`/`BLFA`) · `rel_off`
(u32, offset dentro del payload descifrado) · `logical_len` (u32) · `flags` (u32) · `addr`
(u64, dirección de carga/destino). Ejemplo l1c `za530_pro`: `BLLK rel=0 len=0x4ca80 addr=0x71000000`,
`L1C2 rel=0x4ca80 len=0x50978 addr=0x73018000`.

**`bootarea.img`:** envoltorio distinto — los primeros `0x400` son un preámbulo de alta
entropía (firma/wrapper externo) y el contenedor `IM*H` (`module_id="bootloader"`) empieza en
**`0x400`**. Carga el LK en `0x61100000` (chunk `BLLK`) + `BLFA` 128 B en `0x57000`. `date`=2026-10-19,
`checksum_plain=0xddaf6766` ✅ (coincide con [`ANALOG_RF_BRINGUP_G3_1600.md`](ANALOG_RF_BRINGUP_G3_1600.md) §3).

**`.bin` = contenedor `SDRH`, no `IM*H`:** magic `53 44 52 48` ("SDRH"). Son tablas de
registros/NVRAM **en claro** (entropía 0,4–2,8 bits/byte). No llevan cadenas ASCII de modos.

---

## 2. Mapa de componentes (procesador ↔ imagen ↔ dirección de carga)

De `load_addr`/tabla de secciones (perfil `za530_pro`; las direcciones son iguales en todos
los drones, lo que cambia es el contenido y los tamaños). La **ISA solo se confirma para el AP**
(Thumb-2, por el hook que ya corre ahí); el resto se infiere por dominio y **no se puede
confirmar con el payload cifrado**.

| Imagen | `module_id` | Procesador | Carga (chunks) | ISA | Confirmación |
|---|---|---|---|---|---|
| `ap.img` | `ap` | **Cortex-M7 (AP)** | `BLLK @ 0x00000400` | **Thumb-2** ✅ | ITCM `0x51000` (hook), RAM `0x61180000`; el hook corre aquí |
| `dsp.img` | `dsp` | **DSP** | `BLLK @ 0x73200000` | 🟡 desconocida | región `0x732xxxxx` (buffer RXDFE stock adyacente) |
| `l1c.img` | `l1c` | **L1C (PHY/link)** | `BLLK @ 0x71000000` + `L1C2 @ 0x73018000` (+`L1C3 @ 0x731d8000` en `universal`) | 🟡 Thumb-2 (coherente con parches L1C) | Band-4 en `0x71047xxx`; `rx_state` scan en `0x7302axxx` ⊂ L1C2 ✅ |
| `cp.img` | `cp` | **CP (control/"pigeon")** | `BLLK @ 0x70000000` + `CP2 @ 0x733ca000` | 🟡 desconocida | `/dev/.pigeon_bringup_done`; `0x733cxxxx` = DMA Ch0 |
| `scp.img` | `scp` | **SCP (system/secure ctrl)** | `BLM0 @ 0x62000000` | 🟡 desconocida | `module_type=TSCP`, fecha 2023 (más antiguo) |
| `bootarea.img` | `bootloader` | **LK (bootloader)** | `BLLK @ 0x61100000` + `BLFA @ 0x57000` | 🟡 Thumb-2 | parche LK `0x6110bcc9`, HOOK_RAM `0x61180000` (misma región `0x611xxxxx`) ✅ |

Correlación con la RE previa: las direcciones de parcheo en vivo ya documentadas caen
exactamente dentro de los segmentos que define la cabecera —Band-4 (`0x71047xxx`) en `BLLK`
de l1c; RX continuo (`0x7302a710..0x7302a890`) en `L1C2` (`0x73018000..0x73068978`); parche LK
(`0x6110bcc9`) en `BLLK` de bootarea—. Es decir, la cabecera `IM*H` explica **dónde** vive cada
parche, aunque el código esté cifrado en reposo.

La raíz `/vendor/modem_firmware/sparrow2/*.img` es una **copia del perfil `za530_pro`** (sha256
idénticos en ap/cp/dsp/l1c/scp/pwr/ipc). El perfil activo lo fija `pigeon_current_type` según el
dron emparejado (ver [[perfil-sparrow2-depende-dron]]).

---

## 3. Diferencias por dron (comparación de cabeceras, payload cifrado)

`scripts/sparrow2_imh_inspect.py --compare` sobre `universal`, `wa140` (Mini 4 Pro), `wm1695`
(O3), `za530_pro` (O4 Pro). Como el payload está cifrado, la señal fiable es `checksum_plain`
(texto plano, invariante entre builds) + tamaños + tabla de secciones.

- ✅ **Iguales en todos:** `module_id`, `module_type`, **`load_addr`** (mismo mapa de memoria),
  `enc_id=TBIE`, `module_ver`.
- ✅ **Distinto por dron:** `date_bcd` (wa140 2024-03-25, wm1695 2024-10-12, za530_pro 2026-04-01,
  universal 2026-07-29), `checksum_plain`, `payload_size`/`total_size`. ⇒ **firmware genuinamente
  distinto por dron**, no re-cifrado del mismo texto. (Contrasta con el caso `1400↔1600` del mismo
  dron, donde `checksum_plain` SÍ se mantenía y solo cambiaba el nonce TBIE — ver
  [`OPENDJI_ANALOG_MEJORAS.md`](OPENDJI_ANALOG_MEJORAS.md).)
- ✅ **`universal` es especial:** el más nuevo y el **único con 3 chunks en `l1c.img`**
  (`BLLK`+`L1C2`+**`L1C3 @ 0x731d8000`**, 26 772 B extra). También es el mayor en ap/cp/l1c pero
  su dsp es más pequeño. 🟡 No se puede saber qué añade ese `L1C3` (cifrado). Hipótesis: perfil
  genérico/multi-modo; no hay evidencia de que sea «banda ancha» ni «analógico» — solo que carga
  un segmento L1C adicional.
- ✅ **Tablas `SDRH` por dron:** `rf_nvram.bin`, `cp_nvram.bin`, `share_info.bin` son
  **byte-idénticas en todos los drones** (calibración RF común del front-end). `pwr.bin` e
  `ipc.bin` sí difieren por dron (tabla de potencia / IPC; `za530_pro`==`za530_lite`,
  `wa140`==`wm1695` en ipc). `amt.bin` solo existe en la raíz.
- ❌ **Ningún perfil (incl. `universal`) muestra, a nivel de cabecera o de tabla `SDRH` en claro,
  una capacidad analógica o de banda ancha identificable.** No hay cadenas ni marcadores; lo que
  distinga a cada perfil vive en el payload cifrado.

---

## 4. ¿Rastro de analógico/FM/CVBS en el DSP/L1C stock?

- ❌ **No analizable offline por cifrado.** `dsp.img` y `l1c.img` tienen payload cifrado TBIE
  (entropía ~7,95). `strings`/desensamblado no rinden nada: los pocos aciertos de «fm» son
  subcadenas aleatorias del texto cifrado (p.ej. `"b]VFm?O"`), no símbolos. Las tablas `SDRH`
  en claro (`rf_nvram/amt/ipc`) no contienen tokens `fm/cvbs/ntsc/pal/analog/video/demod/mode`.
  ⇒ **no se puede confirmar ni descartar** un modo oculto **leyendo estas imágenes**.
- ✅ **Evidencia convergente (independiente del cifrado) de que el stock NO expone salida
  analógica demodulada:**
  1. La RX stock entrega **I/Q del RXDFE** al AP (comandos `CMD_IQ_*`, RXDFE «ticking at 1000 Hz»),
     no banda base de vídeo. Nuestra medición OpenDJI: `CMD_IQ_STREAM_I8`/`RAW` son I/Q, y el
     techo era el USB/M7, no un «modo FM» del firmware
     (`framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md`).
  2. El **framework de terceros NO usa un modo stock**: **reinicia el módem con su propia imagen
     candidata sellada** (`brload`), fases `load-candidate`/`start-video`
     ([`FMS1_PRODUCER_RE.md`](FMS1_PRODUCER_RE.md), `SEALED_OBJECT_RE.md`).
     Si el stock ya trajera FM-CVBS activable, no necesitaría sustituir el firmware.
  3. **OpenDJI/AnalG3N** (fork maduro, verificado en G3 1600) añade la demodulación FM **en el
     propio M7** (`CMD_IQ_FIELD_FM=15`, LUT atan2 en ITCM) precisamente porque el stock **no** la
     ofrece ([`ANALG3N_ANALISIS_GEMINI.md`](ANALG3N_ANALISIS_GEMINI.md) §3.1). Nadie «activa» un
     modo analógico de fábrica: todos lo **añaden**.
  4. Nuestra propia cadena demodula FM-CVBS (M7 o A53) sobre el firmware stock; el stock solo
     aporta la radio + RXDFE ([`ANALOG_RF_BRINGUP_G3_1600.md`](ANALOG_RF_BRINGUP_G3_1600.md)).
- 🟡 **Matiz honesto:** «no hay evidencia y no es demostrable offline» no es lo mismo que
  «es imposible que exista». Un modo escondido en el DSP/L1C solo podría confirmarse (o
  descartarse del todo) descifrando TBIE o instrumentando el módem en vivo. Upstream OpenDJI
  post-`c140dbf` dice haber descifrado TBIE offline (AES-128-CTR, `sparrow2-container-encryption.md`),
  pero ese material **no está vendorizado en nuestro snapshot** (`c140dbf`) y descifrar el objeto
  sellado quedó fuera de alcance de sesión (ver `SEALED_OBJECT_RE.md`). **No se pudo; se sugiere
  continuar con otro agente especialista** (descifrado TBIE / análisis del DSP) si se decide abrir
  ese payload.

**Conclusión §4:** ❌ **no hay comando/flag de AP conocido que active una salida analógica del
firmware stock**, y la vía para buscarlo dentro del DSP/L1C está cerrada offline por el cifrado.
La salida analógica es un problema de «de dónde saco las muestras y dónde demodulo», no de un
modo de fábrica.

---

## 5. Conclusión accionable (recomendación)

Comparando las tres opciones del encargo, con números de los frentes existentes:

- **(a) Activar un modo analógico ya presente en el stock** → ❌ **descartado como "camino barato".**
  No hay evidencia de que exista, y ni siquiera se puede buscar offline (DSP/L1C cifrados). Perseguirlo
  exige descifrar TBIE o RE en vivo del módem: es el camino **más caro e incierto**, no el más barato.
- **(b) RAW zero-copy → demod en A53** (ver `ANALOG_RAW_A53`, otro agente) → 🟡 **el más fiel a la
  arquitectura del tercero y el más prometedor.** Reusa `CMD_IQ_STREAM_RAW` (DMA zero-copy, ya medido
  a ~25,5 MB/s) + `fm_cvbs_demod.c` en el A53; saca al M7 del lazo por-muestra. Su límite a cerrar es
  ancho de banda USB a 15,36 MS/s, medible solo en gafas (`FMS1_PRODUCER_RE.md` §3 P1).
- **(c) Discriminador en el M7** → ✅ **ya demostrado end-to-end pero insuficiente en calidad**
  (~8,6 fps, B/N): el M7 va ~3,8× por debajo del tiempo real leyendo el anillo no cacheable
  (`FM_S8_M7_RATE.md`). Sirve como respaldo; no es el techo de calidad.

✅ **Recomendación:** **no invertir en (a).** El firmware stock se usa tal cual (radio + RXDFE); la
palanca de calidad está en (b) demodular en el A53 con RAW zero-copy, con (c) como respaldo ya
integrado. Este frente aporta además una herramienta reutilizable (`sparrow2_imh_inspect.py`) y el
mapa de componentes/segmentos que sitúa cualquier parche futuro (Band-4, RX continuo, LK) dentro de
la imagen correcta.

---

## 6. Entregables

- `scripts/sparrow2_imh_inspect.py` — decodificador de cabecera `IM*H`/`SDRH` + perfil de entropía
  + comparador por dron; `--selftest` PASS (sin datos embebidos, no necesita el volcado).
- Esta bitácora (estructura `IM*H`, mapa de componentes, diferencias por dron, veredicto analógico,
  recomendación).

## Commits

| Hash | Asunto |
|---|---|
| `d67ce41` | feat(fw): decodificador IM*H/SDRH del modem Sparrow2 (header, entropia, compare) |
| `c2cfbb6` | docs(fw): abrir STOCK_MODEM_FW_RE -- IM*H cifrado, mapa de componentes, diferencias por dron, veredicto analogico |
| (este) | docs(fw): registrar hashes en la tabla de commits |

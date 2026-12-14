# Bitácora — Identificación de la ISA del DSP del tercero (RE de la cadena FM/CVBS)

> Frente: reanudación 2026-12-10. Objetivo acotado: **identificar la ISA** del `dsp` que el tercero
> carga (payload +122 KB sobre el stock `za530_pro` 2024-12-11) y abrir el RE de los ~200 KB finales
> (su demod FM→CVBS). Contexto completo en [HANDOFF_DSP_RE](HANDOFF_DSP_RE.md),
> SEALED_OBJECT_RE, [STOCK_MODEM_FW_RE](STOCK_MODEM_FW_RE.md) y la memoria
> `tercero-analogico-dsp-propio`. Análisis **estático offline**; gafas solo si hace falta un volcado nuevo.

## Artefactos (locales, ignorados por git; firmware DJI NO se sube)
- DSP tercero **descifrado** (RAM viva): `captures/sparrow2-plain-alt-20261210-225616/dsp.bin` (368640 B).
- DSP stock-1600 **descifrado**: `captures/sparrow2-plain-stock-20261210-220021/dsp.bin` (258048 B).
- L1C (ARM Thumb-2, comanda al DSP) descifrado: mismas carpetas, `l1c.bin` + `l1c_seg1.bin`.
- Cifrados (identidad de build): tercero `captures/thirdparty-modem-imgs-20241211/dsp.img`;
  stock-1300 `captures/scratch/stock1300/dsp.img`.
- Mapa de carga (de STOCK_MODEM_FW_RE §2): DSP `BLLK @ 0x73200000`; L1C `0x71000000` + `L1C2 @ 0x73018000`;
  AP Cortex-M7 Thumb-2. Región DSP `0x732xxxxx` adyacente al buffer RXDFE.

## Plan
1. Estructura del dump descifrado: cabecera, mapa de entropía por ventanas → separar código vs coeficientes/datos.
2. Identificar la ISA de la región de código (candidatas de DSP de comms: CEVA-X/XC, Tensilica Xtensa/HiFi,
   Hexagon/QDSP6, TI C64x, ADI). Buscar tablas de vectores/constantes, prólogos, endianness.
3. Cruzar con el L1C (ARM, legible) para ver el protocolo de carga/ABI y confirmar el salto al DSP.
4. Diff stock vs tercero para aislar los ~200 KB reescritos.

Herramienta: `framework/sdr/dsp_re/analyze_dsp.py` (análisis estructural/entropía, solo lectura).

## Estado
✅ Fase offline cerrada. **No hay código del DSP en ningún artefacto** (los "volcados descifrados del
DSP" son el buffer IQ del RXDFE). El tercero = **base DSP stock DJI + ~200 KB propios encima** (confirmado
por ciphertext-diff, hallazgo 5). Identificación externa (no verificada por teardown): DSP del baseband S2
= **CEVA-XC**, VLIW propietario **sin desensamblador público** (hallazgo 6). La vía que de verdad da
analógico (AnalG3N/OpenGoggles y nuestra `fm_m7`) **no toca el DSP**: demod FM en el Cortex-M7 con I/Q del
RXDFE. Ver recomendación al final.

## Hallazgos

### ❌→✅ Hallazgo 1 (2026-12-10): el "volcado descifrado del DSP" NO es código — es el buffer IQ vivo del RXDFE
Evidencia (solo lectura, `framework/sdr/dsp_re/analyze_dsp.py` + análisis int16):
- `captures/sparrow2-plain-alt-20261210-225616/dsp.bin` (368640 B) y el stock
  `...-220021/dsp.bin` (258048 B): entropía **uniforme ~6.5** de principio a fin (sin región de código
  de menor entropía), **todos** los int16 LE acotados **exactamente a ±1448** (= round(1024·√2)), std≈771.
  El código tendría int16 en todo el rango ±32768.
- Autocorrelación del flujo int16 **idéntica en stock y tercero**: lag1≈0.09, lag2≈−0.66, lag4≈+0.87,
  **lag24≈−0.995** ⇒ señal **periódica** (periodo ≈48 muestras), no instrucciones.
- Des-intercalando por **4**, salen **4 sub-flujos** cada uno un seno suave (lag1≈+0.87). Coincide con
  las **4 cadenas de IQ intercaladas** de [ANALOG_MRC_DSP](ANALOG_MRC_DSP.md) y con el "buffer RXDFE en
  `0x732xxxxx`" de [STOCK_MODEM_FW_RE](STOCK_MODEM_FW_RE.md) §2.
- ⇒ El volcado en `0x73200000` (RAM viva) es el **buffer de muestras IQ del RXDFE (4 cadenas, tono
  recibido/en bucle)**, no la imagen de código del DSP. Por eso stock y tercero se ven iguales y la
  entropía ~6.5 "tipo coeficiente" del handoff: eran **muestras IQ**, ni código ni coeficientes.

### ✅ Hallazgo 2 (2026-12-10): calibración del volcador — ap/l1c/cp SÍ son código ARM Cortex-M
Los otros volcados de la misma carpeta sí son código descifrado válido:
- `ap.bin`: tabla de vectores Cortex-M (SP inicial `0x2006e500`, reset `0x000037dd`, handlers por
  defecto repetidos); int16 rango completo; desensambla como Thumb-2 válido.
- `l1c.bin`: SP `0x2008c478` + tabla de vectores Cortex-M. ✅ **l1c = ARM Cortex-M** (confirmado; antes
  era 🟡 inferido en STOCK_MODEM_FW_RE).
- `cp.bin`: SP `0x200682f0` + tabla de vectores Cortex-M. ✅ **cp = ARM Cortex-M** (antes 🟡 desconocida).
- ⇒ `dump-plain` funciona y captura código real para ap/l1c/cp. El `dsp` es la excepción **porque su
  `load_addr 0x73200000` es, en runtime, el buffer IQ** (el RXDFE hace DMA ahí). **El código del DSP
  no se capturó**: o vive en otra dirección (memoria de programa separada), o la imagen se sobreescribe
  al arrancar el DSP. Para obtenerlo haría falta volcar `0x73200000` **justo tras el fastboot, antes de
  que arranque el DSP**, o volcar la región de programa del DSP (dirección por determinar).

### ✅ Hallazgo 3 (2026-12-10): el diff de volcados "6.8% iguales = DSP reemplazado" es comparar dos buffers IQ
Reproducido el número del doc [ALT_MODEM_BRINGUP](ALT_MODEM_BRINGUP.md) §419 con sus mismos artefactos:
- 3P `dsp.bin` (368640) vs baseline 2024-12-11 `...-230420/dsp.bin` (245760): **6.81% bytes iguales**,
  pero **uniforme en los 60 bloques de 4K** (6.37–7.37%) y **0 bloques >50%**. El baseline también está
  **acotado a int16 ±1448** (otro buffer IQ).
- 3P vs stock-1600: 3.84% uniforme (señal con otro escalado/sesión ⇒ menos coincidencia por azar).
- ⇒ No hay **ninguna** región de código compartido. Una base de código común de ~164 KB forzaría una
  zona contigua ~100% igual; no existe. El "6.8%" es la coincidencia por azar entre dos instantáneas IQ
  independientes del mismo tono acotado. La conclusión "el DSP está reemplazado" se sostiene por **otra**
  evidencia (el `dsp.img` **cifrado** es +122 KB y el ciphertext-diff, §444 del doc, que compara payloads
  cifrados reales — válido), pero el **byte-diff de los volcados NO es evidencia de código**.

### ✅ Hallazgo 4 (2026-12-10): el payload descifrado del DSP NUNCA se observó; AP/L1C solo hacen IPC con el DSP
- `ap.bin` (Cortex-M7, stock) expone del DSP **solo buzones IPC**: `DA_AP_2_DSP`, `DA_AP_F_DSP`,
  `LOCAL_L1C_2_DSP`/`LOCAL_DSP_2_L1C`, `da_dsp_ipcrecv`, `DspErr`. No hay magic de imagen de DSP, ni
  nombre de ISA, ni cargador/`elf`/`coeff`/`pmem`. `l1c.bin` expone `dsp_2_l1c`/`rxdfe_int`.
- ⇒ Ni AP ni L1C **cargan** el firmware del DSP; solo intercambian mensajes con el DSP ya en marcha por
  SRAM compartida. El `dsp.img` lo descifra y arranca el **BootROM del propio módem** (clave TBIE en OTP).
- El literal `0x73200000` lo referencian AP (2×) y L1C (3×): es el **buffer IQ/datos compartido** visible
  desde el AP (y por eso lo leímos como "DSP"). La **memoria de programa del DSP es privada del núcleo
  DSP y no aparece en el mapa de RAM visible desde el AP** en ningún momento. 🟡 Hipótesis fuerte (coherente
  con todas las medidas): el `load_addr 0x73200000` del header es un **staging**; el módem lee ahí la
  imagen cifrada, la descifra a la PM privada del DSP y reutiliza `0x73200000` como buffer IQ del RXDFE.

### Consecuencia / evaluación del camino
- **La ISA del DSP y su demod FM/CVBS no son identificables offline con los artefactos actuales ni, muy
  probablemente, con ningún volcado del lado AP**: el código descifrado del DSP solo existe dentro de la
  PM privada del DSP tras el descifrado en-chip. Un volcado nuevo de `0x73200000`:
  - **tras el boot** = buffer IQ (lo que ya tenemos);
  - **antes del boot** = imagen **cifrada** (que ya tenemos del objeto sellado/fastboot).
  Ninguno da código descifrado. Es el **mismo muro de silicio** (TBIE/OTP + PM privada) que bloquea a los
  proyectos públicos (SEALED_OBJECT_RE §"clave TBIE no disponible").
- 🟡 Único experimento gafas con alguna posibilidad (baja): barrer **otras** direcciones `0x7xxxxxxx` en
  vivo por si la PM del DSP estuviera, inesperadamente, mapeada y fuera legible desde el AP. Especulativo.
- ✅ **Ganancia lateral para NUESTRA vía:** `0x73200000` es el **buffer IQ de 4 cadenas accesible desde el
  AP** — justo la fuente que necesita el camino independiente I/Q→A53/M7 ([ANALOG_RAW_A53](ANALOG_RAW_A53.md)),
  que **no requiere** el código del DSP. El RE del DSP del tercero no es necesario para nuestro objetivo.

### ✅ Hallazgo 5 (2026-12-10): ciphertext-diff confirma stream cipher y "base stock + cola propia"
Prueba OFFLINE sobre los payloads **cifrados** (start=0x260), stock-1300 vs tercero (mismo nonce TBIE):
- **AP**: cifrado **99.43% idéntico** (primera dif `0x65c`, última `0x4e56d`). ⇒ TBIE se comporta como
  cifrado de flujo con keystream compartido por nonce; el tercero solo mete un **parche minúsculo** en el AP.
- **DSP base (0..244800)**: cifrado 69.69% idéntico; **36/60 bloques de 4K >90% idénticos** (plano
  intacto = base stock DJI sin tocar), los **últimos bloques 0–36%** (reescritos). Primera dif `0x370`.
- **DSP cola (>244800)**: 122656 B, entropía **7.998** (bien cifrada, contenido nuevo).
- ⇒ Confirma la lectura de Felipe: **tomaron el `dsp.img` stock `za530_pro` 2024-12-11 (ya en las gafas
  vía OTA 1300), conservaron su cabecera/clave y reescribieron/añadieron los ~200 KB finales.** No es una
  imagen DJI íntegra "sacada de algún sitio". 🟡 Sigue abierto cómo cifran la cola (>244800) donde el
  keystream stock no alcanza.
- ⚠️ **Límite del truco keystream para NOSOTROS:** descifrar requiere un **plano** de referencia; para el
  AP lo tenemos (su volcado ES código), pero para el **DSP el "volcado" es IQ, no el plano** ⇒ no podemos
  derivar el keystream del DSP ni descifrar su base offline. El tercero sí pudo porque reescribió sobre un
  plano que ellos obtuvieron por alguna vía (no documentada aquí); nosotros no lo tenemos.

### ✅ Hallazgo 6 (2026-12-10): identificación externa del hardware — DSP del S2 ≈ CEVA-XC (sin verificar por teardown)
De la RE pública (lectura de repos; es evidencia externa, NO verificada por nosotros):
- **Cloud-121** (`KNOWLEDGE_BASE.md`): el DSP del baseband **S2** (`dsp.img @0x73200000`, el nuestro) lo
  marca como **CEVA-XC-class vector DSP**, pero **inferencia** ("[I, high confidence]", "no public teardown
  of the O4/Sparrow2 generation", por linaje de chips). El vendor **CEVA** sí está **confirmado por símbolo**
  (`SS_CEVA_DMA`) pero en el **otro** DSP, el de **vídeo E3T** (ss_dsp0/1.fw, también IM*H+PRAK/TBIE),
  no en el S2. **CEVA-XC = ISA VLIW propietaria, manuales NDA, sin desensamblador público** (proponen un
  SLEIGH de Ghidra desde cero, semanas). **Nadie descifró `dsp.img` ni ss_dsp*.fw** (muro TBIE). Descartan
  el DSP porque "is the sample-cruncher, not the mode-switch checker" y "CEVA id does NOT bypass TBIE".
- Cloud-121 corrobora nuestra medición: `RXDFE → SHARERAM 0x731d8000`, `CMD_IQ_CAPTURE` = I/Q 15.36 MSPS.
  Nuestro buffer `±1448` en `0x73200000` son esas muestras.
- **AnalG3N / OpenGoggles**: demod **FM/MRC en el Cortex-M7 CP ocioso** (624 MHz) del Sparrow2, hook en RAM,
  I/Q del RXDFE DMA. **No tocan el DSP.** = nuestra línea `fm_m7` / [ANALOG_RAW_A53](ANALOG_RAW_A53.md).
- (`Twotoz/toz` → 404.)

## Experimento de barrido temporal (diseño, 2026-12-11) — "salgamos de dudas"
Idea de Felipe: no fiarse de una foto; volcar memoria en **varios momentos** y **dos estados** (stock /
tercero) y ver qué cambia en el tiempo vs qué es estable (=código). **Dato nuevo que lo justifica:**
`sparrow2-architecture.md` §4 marca la DSP como **"DSP core RAM" con dirección DESCONOCIDA**; el
`load_addr 0x73200000` del header `dsp.img` es la **SHARERAM/buffer IQ**, no el código. Nunca hemos
mirado dónde el `fastboot flash dsp` deja el **código descifrado** del DSP (lo descifra en RAM con la clave
del chip). Puede estar en otra dirección mapeada y legible por `hexdump` desde la consola LK.

**Prueba offline ya hecha (con volcados existentes):** stock t1 vs t2 → `ap/cp/l1c` **99.5–99.7%
idénticos** (código estable), `dsp` (0x73200000) **4.93%** y senoidal `±1448` (buffer IQ vivo). Confirma
que el método del diff temporal separa código de buffer.

**Herramientas (nuevas, probadas, bajo control de versiones):**
- `framework/sdr/dsp_re/recon_map.py`: barrido de reconocimiento por consola LK (`hexdump`), ventana
  256 B por paso sobre rangos dados; registra `mapped/entropy/sha16/i16min/i16max` a un `.tsv`. Reusa la
  infraestructura de boot/consola de `sparrow2_lk_dump.py`. Soporta `--stage` (poner imágenes descifradas)
  y `--pre-cmd 'mb 0x6110bcc9 0x57'` (no-chain, no arranca el DSP).
- `framework/sdr/dsp_re/diff_recon.py`: cruza los `.tsv` (t1/t2 × stock/alt) y señala **candidatas a
  código del DSP** = mapeado + **estable en el tiempo** + **NO rango IQ ±1448** + **difiere stock↔alt**.

**Protocolo en gafas (requiere autorización + conectar; todo RAM volátil, sin flash, restaura stock):**
1. Estado **stock**: `brload bootarea` → `mb 0x6110bcc9 0x57` → `fastboot flash` de las 12 imágenes stock
   `za530_pro` (sin arrancar) → barrer t1, esperar ~60 s, barrer t2.
2. Estado **tercero**: igual pero con el `dsp.img` del tercero (empujado a `/data/local/tmp`) → t1, t2.
3. Offline: `diff_recon.py` → localizar la región de código del DSP (si es legible) y el diff stock↔alt.
   Luego volcar completas las candidatas con `sparrow2_lk_dump.py` para RE.

**Rangos propuestos** (RAM conocida + margen; NO barrer periféricos a ciegas):
`0x00000000:0x00100000:0x4000` (AP/ITCM/hook/lk_blfa), `0x20000000:0x20200000:0x4000` (SRAM AP),
`0x60000000:0x62000000:0x20000` (LK/ipc/HOOK_RAM), `0x70000000:0x74000000:0x20000` (L1C/CP/DSP-share/pwr),
`0x74000000:0x7b000000:0x100000` (buffers altos). Recon grueso primero; zoom fino donde haya código estable.

**Límite honesto:** si la "DSP core RAM" del CEVA no está en el mapa legible por el LK (bus privado), no
aparecerá — pero el barrido nos dirá **qué es legible**, que es justo lo que no sabemos.

**Runbook (fase `recon` ya integrada en `Invoke-AltModemBringup.ps1`; ejecutar con gafas conectadas):**
```powershell
$alt    = '<REPO_ROOT>\framework\sdr\Invoke-AltModemBringup.ps1'
$bypass = 'mb 0x6110b1b9 0xe7','mb 0x6110b200 0x04','mb 0x6110b201 0xe0'   # bypass auth LK #2 (para alt)
# 1) grueso (stride 1 MiB, ~400 sondas, rapido): mapea que bloques responden
& $alt -Phase recon -ImgSet stock -ReconMode coarse -Yes
& $alt -Phase recon -ImgSet alt   -ReconMode coarse -VerifyBypass $bypass -Yes
# 2) fino (stride 64 KiB; localiza regiones ~245 KiB del DSP)
& $alt -Phase recon -ImgSet stock -ReconMode fine -Yes
& $alt -Phase recon -ImgSet alt   -ReconMode fine -VerifyBypass $bypass -Yes
& $alt -Phase restore -Yes
# 3) analisis OFFLINE (estable=codigo, cambia=buffer; candidatas = no-IQ + difiere stock/alt)
python -I framework\sdr\dsp_re\diff_recon.py captures\recon-coarse-stock-* captures\recon-coarse-alt-*
```
Cada `recon` hace `--repeat 2` (t1/t2 en la misma sesión LK, gap 45 s) para el diff temporal. Los `.tsv`
van a `captures/recon-*` (ignorado). Interpretación: una región **mapeada + estable t1↔t2 + NO ±1448 +
que difiere stock↔alt** y de tamaño ~245–367 KB es la candidata a **código del DSP en claro**; volcarla
entera con `sparrow2_lk_dump.py` para el RE.

### ✅ Hallazgo 7 (2026-12-11): el barrido a ciegas no sirve — leer no-mapeado cuelga el LK; modo contiguo sí
Ejecutado en gafas (`-Phase recon`). Resultados:
- **Prueba temporal con volcados existentes** (ya citada arriba): stock t1 vs t2 → `ap/cp/l1c` 99.5–99.7%
  estables, `dsp` 4.93% + senoidal ±1448. Confirma código vs buffer. ✅
- **Barrido por sondas (stride 1 MiB) FALLA:** de 416 sondas solo mapeó `0x00000000` (la 1ª); el resto
  (incl. `0x61100000`=LK, siempre presente) salió "no mapeado". Diagnóstico dirigido: leer una dirección
  **no mapeada** (`0x10000000`) **cuelga la sesión LK de forma irrecuperable** — las lecturas siguientes a
  direcciones válidas también fallan, ni con `sync_prompt` robusto. ⇒ **no se puede sondear a ciegas**.
- **Modo contiguo (`--contiguous`) SÍ:** lee bloques consecutivos y **para en el primer hueco** (que es
  donde la sesión muere). Validado en el LK: `0x61100000`→`0x6111f000` = **32/32 mapeado a ~22 sondas/s**
  (fiable y rápido). ⇒ Estrategia corregida: barrer **un rango contiguo por sesión LK**, empezando en una
  dirección mapeada conocida; el diff temporal se hace con **ejecuciones separadas** (re-boot+re-stage),
  no con `--repeat` (un hueco mata la sesión). Herramienta: `recon_map.py --contiguous`;
  `Invoke-AltModemBringup.ps1 -Phase recon -ReconContiguous -ReconRanges '0x73000000:0x74000000:0x1000'`.

### ✅ Hallazgo 8 (2026-12-11): mapa real de `0x73xxxxxx` — no hay código del DSP legible ahí
Barridos contiguos en gafas (stock, dsp stageado):
- `0x73000000`→`0x7307f000` (512 KB, 128/128 bloques) luego **hueco** en `0x73080000`: es `pwr`
  (entropía 0.88) + `L1C2` + `CP2` (entropía ~6, i16 completo) — **código ya conocido**, ningún bloque
  extra de ~245 KB tipo dsp.
- `0x73200000`→`0x732ff000` (**1 MB, 256/256 bloques**): **TODO IQ** (i16 ±1448, entropía ~5.9). Ni un
  bloque de código. El buffer IQ del RXDFE ocupa ≥1 MB.
- ⇒ En toda la zona `0x73xxxxxx` legible desde el LK **no existe** el código descifrado del DSP. O va a
  la "DSP core RAM" privada (bus del CEVA, fuera del mapa del Cortex-M del LK), o el `dsp.img` es sobre
  todo datos/coeficientes que el RXDFE consume/pisa. 🟡 En curso: stage parcial (solo hasta `dsp`, sin
  `l1c/cp/ap`) para leer `0x73200000` antes de que el RXDFE lo sobreescriba con IQ.

### ✅✅ Hallazgo 9 (2026-12-11) — ROMPE EL MURO: el dsp descifrado SÍ es legible con STAGE PARCIAL
Idea de Felipe (timing). Si se stagea **solo hasta `dsp`** (modem-pub_key…dsp, SIN `l1c/cp/ap`), el RXDFE
**no arranca** y `0x73200000` conserva el **dsp.img descifrado quieto** (ya no IQ):
- `0x73200000`→`~0x73237000`: i16 **rango completo ±32768**, entropía 0.9–7.8 por bloque (código + datos
  + tablas), luego **ceros** (padding/bss) → tamaño ~225–240 KB ≈ dsp stock 244800 B. **Ni rastro de IQ.**
- ⇒ El código/datos descifrados del DSP **SÍ** están en `0x73200000` cuando el RXDFE no los ha pisado. El
  "muro" era de **timing/staging**, no de PM privada. Se corrige el hallazgo 1/4 en ese punto.
- Siguiente: volcar completo el dsp descifrado **stock** (`0x73200000:0x3c000`) y **tercero**
  (`:0x5a000`, con su dsp.img + bypass), y **diff** → el código FM/CVBS del tercero EN CLARO. Luego RE/ISA.
- ✅ **dsp stock descifrado volcado** (`captures/dsp-plain-stock-predsp/dsp_plain.bin`, 245760 B):
  entropía 6.50, i16 ±32768, **75% de valores fuera de ±1448** (IQ sería ~0%), cabecera estructurada
  (`01 00 00 00 | 00 10 00 00 | …`). **Dos volcados en momentos distintos = 100.00% idénticos** ⇒
  **estable = firmware real, NO senoidal** (verificación pedida por Felipe). En curso: volcado del tercero.

### ✅✅ Hallazgo 10 (2026-12-11): par DSP descifrado en claro, verificado — listo para RE
- **stock** `captures/dsp-plain-stock-predsp/dsp_plain.bin` (245760 B): 2 volcados **100.00%** idénticos.
- **tercero** `captures/dsp-plain-alt-predsp/dsp_plain.bin` (368640 B): 2 volcados **99.78%** idénticos
  (0.22% datos de runtime). Mismo header estructurado que el stock (`01 00 00 00 | 00 10 00 00 | …`).
- **Diff PLAINTEXT stock↔tercero:** base (0..245760) solo **17.88%** igual (47/60 bloques <10%; cabecera
  común hasta `0x361`) + **cola nueva de 122880 B** (`0x3c000..0x5a000`). El tercero reescribió el DSP a
  fondo, no solo añadió cola. (El ciphertext-diff del hallazgo 5 daba 69% — el plaintext real manda.)
- ⇒ Entregado a un subagente **Opus 5.5 (high)** para: estructura del contenedor/header, identificación
  de la ISA con evidencia (CEVA-XC es hipótesis externa, verificar), y RE de la cadena FM/CVBS (el diff).
  Su bitácora: `docs/temas/DSP_ISA_RE_OPUS.md`. Firmware DJI descifrado: **NO al repo**.

### ✅ Hallazgo 11 (2026-12-11): veredicto del RE (subagente Opus) — ver [DSP_ISA_RE_OPUS](DSP_ISA_RE_OPUS.md)
- **Contenedor:** blob con tabla de comandos de copia (no ELF); dsp plano en `0x73200000` con cabecera
  `01 00 00 00 | 00 10 00 00` + tabla cada 0x20 B, **idéntica stock/tercero**. Imagen **stripped** (sin
  símbolos/strings).
- **Runtime común** `0x0–0x7200` (~28 KB) igual en ambos; el tercero mete un **stub nuevo en `0x361`** y
  **reescribe el cuerpo de código** desde `0x7300` (hasta ~`0x48000`, con mucho NOP-padding).
- **ISA:** unidad base **16-bit**, instrucciones **32-bit en paquetes VLIW**, NOP=`0x3ca0`. Descartadas
  ARM/Thumb/ARM64/MIPS/PPC/SH/TriCore/**C64x**/XCORE/RISC-V/SPARC/M68K/Xtensa. Veredicto: **VLIW
  propietario (confianza ALTA)**; CEVA-XC específicamente = coherente pero **no confirmable** sin
  toolchain (confianza baja-media).
- **Cadena FM/CVBS del tercero = CÓDIGO, no tablas.** No hay arrays FIR grandes. Solo una **LUT suave de
  449 int16 en ~`0x52000`** (rampa decreciente ≈−24/paso → candidata a ganancia/deénfasis/ventana) y un
  **blob de ~16 KB en `0x4e000–0x52000`** (no float32). ⇒ La vía "copiar coeficientes" queda **refutada
  por los datos**: la lógica está en código VLIW no legible sin SLEIGH/toolchain (inexistente en público).

## Recomendación (2026-12-11, actualizada con el RE)
1. **RE instrucción-a-instrucción del DSP: no viable** (ISA VLIW propietaria sin desensamblador/toolchain
   público; construir un SLEIGH desde cero sería semanas sin garantía). **No perseguirlo.** Sí es
   aprovechable como *conocimiento*: estructura, la LUT de 449 valores y el blob de 16 KB (parámetros de
   diseño, no copyright en sí).
2. **Vía productiva y publicable = demod FM→CVBS en el Cortex-M7** (`framework/sdr/fm_*`, ya avanzado:
   `fm_cvbs_demod.c`, `s2_fm_rx.c`, `test_fm_cvbs` ALL PASS), con I/Q del anillo RXDFE (`0x73278000`,
   formato en `s2_shareram.h`/`ANALOG_RAW_A53`). No necesita el código del DSP; reimplementa el
   **algoritmo** (FM wideband → luma/croma → CVBS), que es estándar.
3. **Atajo (no publicable):** cargar en RAM el juego del tercero con el bypass da vídeo ya, pero es
   firmware DJI-derivado.
1. **El RE del demod del DSP del tercero NO es la vía.** Requiere su código descifrado (muro TBIE/OTP, que
   bloquea a todos los proyectos) **y**, aun teniéndolo, no hay toolchain público para CEVA-XC (semanas de
   SLEIGH sin garantía). Nadie lo ha hecho públicamente. Queda como **curiosidad documentada**, no camino.
2. **La vía realista y ya validada por terceros** (AnalG3N/OpenGoggles) y por nosotros: **demod FM en el
   Cortex-M7 con I/Q del RXDFE** (`fm_m7`, ANALOG_RAW_A53). `0x73200000` (nuestro buffer IQ) y
   `SHARERAM 0x731d8000` + `CMD_IQ_CAPTURE` son la fuente. **No necesita el DSP.**
3. **Atajo pragmático** (si se quiere vídeo ya, sin RE): replicar al tercero cargando en RAM su juego
   `dsp/l1c/cp/ap` 2024-12-11 con el bypass (plan de SEALED_OBJECT_RE §"Plan"). Es firmware de DJI → no al
   repo público.

## Hallazgo 12 (2026-12-11): base = OTA-1300 za530_pro; cifran la cola con el CHIP COMO ORÁCULO
Herramienta nueva: `framework/sdr/dsp_re/xor_recon.py` + escaneo de IV sobre 444 imágenes IM*H locales.
Material: `thirdparty-modem-imgs-20241211/dsp.img` (cifrado tercero, 368064 B), todos los `dsp.img` stock,
y el volcado en claro del tercero `captures/dsp-plain-alt-predsp/dsp_plain.bin`.

- ✅ **Base identificada con precisión por el IV.** El IV del DSP del tercero (`341f8e89ed77…`) coincide con
  **UNA sola** de 444 imágenes: `vendorscan/ota1300/…/za530_pro/dsp.img` (**OTA-1300, build 2024-12-11**).
  → construyeron **directamente sobre ese archivo de DJI**, **conservando su IV** (y por tanto su keystream).
- ✅ **Contra la base correcta (mismo IV): 69,7% idéntico verbatim** (runs grandes de 39/28/27/22 KB de
  código DJI intacto), **~30% del cuerpo reescrito in situ**, **+122.656 B de cola nueva** (payload base
  244.800 → tercero 367.456). **Reconcilia el "69%" del ciphertext-diff previo: ERA el correcto.** El
  "17,88% plaintext" de antes comparaba contra el **build equivocado (1600, IV `4871fc3f`)**: el volcado
  `dsp-plain-stock-predsp` es del 1600, no del 1300 — por eso parecía reescritura total. No lo es.
- ✅ **"¿Dónde cortar/pegar?" → la tabla de copia.** Header en claro con **tabla de entradas idéntica**
  stock/tercero (`0x9aa0b41f/0xf8000000`, `0x3ca00000/0x9aa0001f`, …); formato autodescriptivo
  (origen→dirección→longitud). Injertan editando/añadiendo entradas, no adivinando.
- ✅ **"¿Por qué no traer el firmware analógico entero?" → no se puede mover entero:** (a) el contenedor
  está atado a la clave OTP+IV de *este* equipo (otro producto no descifra aquí); (b) `ap/cp/l1c` están
  acoplados al módem+emparejamiento `za530_pro` del G3; (c) los equipos DJI con analógico usan
  probablemente otro SoC y el G3 no tiene "firmware analógico" que traer. Solo el payload DSP es movible.
- ✅✅ **CÓMO cifran la cola sin la clave = el propio chip como ORÁCULO (inferencia fuerte, única consistente).**
  Keystream recuperado (`cipher_terc XOR plain_terc`, 367.456 B): **entropía 7.9995 bits/byte, NO periódico**
  en ningún P (16…244800, match 0.004 = azar). ⇒ la cola (pos 244.800+) tiene keystream que **no se reutiliza
  del base** y **no existe en ningún archivo stock** (ese IV solo está en la base de 244.800 B). Como además
  **no tienen la clave** (lo prueba el bypass de firma), el único mecanismo posible: con la firma bypasseada
  el chip descifra cualquier ciphertext → le dan ciphertext conocido y **vuelcan la RAM descifrada** →
  recuperan el **keystream de cualquier posición/IV** → `cipher = su_código XOR keystream`. La clave nunca
  sale del chip. **Es la misma capacidad que usamos para los volcados en claro.**
- ❌ **Hipótesis "imagen DJI de otro producto" DESCARTADA:** es **específicamente za530_pro** (mismo IV + 70%
  del mismo código), no un firmware ajeno.

## Hallazgo 13 (2026-12-11): el ORÁCULO funciona en perfiles arbitrarios — la cola del tercero es, en parte, código DJI de un perfil grande (wa520)

Primer uso del **chip como oráculo sobre un perfil que NO es el de las gafas**: descifrado del
`dsp.img` de **`wa520` (OTA-1300**, payload 357824 B) por staging parcial. Preámbulo stock de
`za530_pro` + `--stage modem-sparrow-dsp:<wa520>` + bypass de firma; **sin** `l1c/cp/ap` y con el
no-chain `mb 0x6110bcc9 0x57` (respeta el timing: el RXDFE no arranca ⇒ `0x73200000` conserva el
DSP descifrado, no el buffer IQ). UART: `verify image:dsp … Verify success` (wa520 es DJI-firmado,
pasa auth). Volcado `captures/dsp-plain-wa520-predsp/dsp.bin` (360448 B). **Validado código, no IQ:**
header `01 00 00 00 00 10 00 00`, `frac|i16|>1448 = 0.471` (IQ daría ~0). ⇒ **el oráculo descifra
cualquier `dsp.img` que le demos; podemos hacer el diferencial en claro de toda la familia.**

**Diferencial cola-del-tercero vs wa520 (plaintext):**
- La **cola de 122.656 B** del tercero contiene un **bloque contiguo verbatim de wa520**, reubicado
  a **delta +133472** (la cola `terc@0x3bc40` ↔ `wa520@0x1b2e0`): **56.110 B = 45,7% de la cola**
  en runs ≥64 B (el mayor **5321 B**, varios de ~4126 B). No son coincidencias dispersas: es un
  **injerto de código DJI de perfil grande**.
- A cualquier alineación (k-mers 32 B), **48,7% de la cola existe verbatim en wa520**. La base del
  tercero comparte **35,6%** con wa520 (runtime común del DSP). Todo el tercero: **38,9%** verbatim
  en wa520.
- Matiz: la mitad "emparejada" de la cola es sobre todo **runtime genérico** — aparece casi igual en
  wa520 (48,7%) y en el stock `za530_pro`-1600 (48,2%); la **unión** solo cubre **51,1%**.
- **~49% de la cola NO está en wa520 ni en la base ni en el stock-1600** ⇒ candidato a **otro perfil
  grande** (wa140/wa233/wa521/wm1695) o **glue propio del tercero**. Pendiente: descifrar otro
  perfil grande con el oráculo y reintentar la cobertura (cierra el origen del ~49% restante).

**Veredicto parcial:** la cola "nueva" del tercero **no es código inédito**; al menos ~46% es
**código DJI verbatim del DSP de wa520** (perfil grande), injertado sobre `za530_pro`. Esto refuerza
el encuadre del exposé/legal: redistribuyen **código propio de DJI** (de un perfil de otro dron),
no una reimplementación propia. Reproducible: mismo comando con `--stage modem-sparrow-dsp:<perfil>`
y `--region dsp:0x73200000:<round_up_4k(payload)>` (wa520 = `0x58000`). Firmware DJI: NO al repo.

## Hallazgo 14 (2026-12-11): la cola = injerto DJI (wa520) + runtime + ~36 KB de VLIW PROPIO del tercero (NOP-pesado)

Segundo perfil grande por oráculo: `wm1695` (OTA-1300, payload 359040 B) →
`captures/dsp-plain-wm1695-predsp/dsp.bin` (código: header OK, `frac|i16|>1448=0.473`).
**Añadir wm1695 a wa520 NO sube la cobertura de la cola** (48,7% → 48,9%): los perfiles grandes
cubren *el mismo* ~49% (runtime compartido + el bloque de wa520). Unión wa520∪wm1695∪stock-1600∪base
= **51,1%**. ⇒ el **~49% restante de la cola no está en ningún DSP de DJI descifrado**.

**Caracterización de ese ~49% (clasificando la cola en tramos DJI/desconocido/cero, k-mer 32 B):**
- **Región DJI (~38.112 B):** entropía **7,18**, densidad NOP `0x3ca0` **9,5%** → código **denso,
  bien empacado** (el injerto verbatim de wa520).
- **Región DESCONOCIDA (~36.416 B):** entropía **3,99**, densidad NOP **58,3%**. Un bloque de 32 B
  de NOP puro casaría con DJI; que **no** case ⇒ son **paquetes VLIW con instrucciones reales
  intercaladas** que no existen en DJI → **código autoría del tercero**.

**Interpretación (🟡 hipótesis):** el contraste 58,3% vs 9,5% de NOPs sugiere que el tercero emite
VLIW con un **ensamblador rudimentario / a mano** (≈1 instrucción útil por paquete, resto NOP),
frente al compilador de DJI (empacado denso). Eso explica el "hueco negro": **sí** pueden autorar
algo de VLIW (lo justo para su cadena), pero sin el toolchain de DJI el resultado es NOP-pesado.

**Síntesis del origen de la cola de 122 KB:** (a) bloque de **código DJI verbatim de wa520**
(~38 KB denso, delta +133472), (b) **runtime del DSP** compartido con todos los perfiles,
(c) **~36 KB de VLIW propio del tercero** (NOP-pesado, en ningún DSP de DJI), (d) relleno a cero.
No es "un archivo ajeno de DJI" entero ni código 100% propio: es un **híbrido injerto+autoría**.

✅✅ **BARRIDO EXHAUSTIVO del oráculo (2026-12-11, `oracle_sweep.ps1` + `oracle_coverage.py`):**
descifrados **40/40 contenidos únicos** (0 fallos) = **todos los perfiles × todos los builds**
(1300/1400/1600/baseline), deduplicados por **SHA256 del ciphertext** (no por IV: el dsp del tercero
comparte IV `341f8e89` con stock1300 pero su contenido difiere — corrección de Felipe). Región por
imagen = `round_up_4k(payload)`. Cobertura de la cola del tercero por la **UNIÓN de las 39 fuentes
DJI = 51,2%** ⇒ **48,8% (~36.384 B) NO existe en NINGÚN dsp de DJI** (ningún perfil, ningún build).
Mirar todas las OTAs **no cambia la conclusión** (48,9% solo-1300 → 51,2% con todo). Residuo no-DJI:
entropía **3,86**, NOP `0x3ca0` **59,6%**; parte DJI: entropía 7,22, NOP 8,3%. ⇒ el **~49% de la cola
es VLIW autoría del tercero**, NOP-pesado (ensamblador rudimentario, 🟡). El bloque DJI de la cola es
**runtime/código común a todos los perfiles** (las fuentes top son incluso perfiles pequeños), no
exclusivo de un perfil grande. Firmware DJI: NO al repo. Volcados en `captures/dsp-plain-oracle/<sha>/`.

## Hallazgo 17 (2026-12-11): FRENTE NUEVO — el VRX en operación: el buffer IQ vivo como punto de tap (vía M7 limpia)

En vez de analizar el *código* del DSP, analizar el **dato vivo**: el volcado "erróneo" (senoidal) en
`0x73200000` cuando el RXDFE corre = **buffer IQ digitalizado**. Caracterizado como señal (Python puro,
3 volcados independientes, consistente):
- **Escala:** int16 saturado a **±1448** exactos (mean≈0).
- **Layout (de-intercalado):** el limpio es **P=4 lanes** = **2 cadenas COMPLEJAS intercaladas
  `[A_I, A_Q, B_I, B_Q]`**. Pruebas: fase relativa lane1−lane0 = **−88/−89°** y lane3−lane2 = **−89/−90°**
  (⇒ pares I/Q), y lane2−lane0 = **−169/−171°** (⇒ las 2 cadenas ven **la misma señal**, diversidad).
- **Ganancias fijas:** cadena A RMS≈1020, cadena B RMS≈407 (≈2,5×), estable entre volcados (no es ruido).
- **Combinación (idea de Felipe, validada):** la **suma naïve casi se cancela** (ratio 1,28, por el desfase
  ~180°); la **suma alineada en fase combina** (1,94×). ⇒ hay que hacer **MRC** (alinear fase + pesar por
  SNR, A≈2,5×B), no sumar en crudo.
- **Snapshots actuales = tono CW** (autocorr complejo |r|=1,00 a todo lag) ⇒ portadora sin modular del
  canal, **no vídeo**: no se puede demodular vídeo de estos volcados (falta un TX analógico real en el aire).

**Arquitectura limpia que implica (publicable, sin código DJI):** tap `[A_I,A_Q,B_I,B_Q]` → formar 2
cadenas complejas → **MRC** → 1 flujo IQ → **demod FM** (diferenciar fase) → CVBS, en el M7/A53. Define
exactamente qué debe hacer nuestro `fm_cvbs_demod`. **Abierto:** (1) validar end-to-end con un **TX
analógico real** en el canal; (2) medir el **sample rate** (mapear a BW de vídeo); (3) **throughput** —
para tiempo real hay que leer `0x73200000` a velocidad (DMA desde el M7 del propio módem; por UART/ADB es
inviable). El G3 tiene 4 antenas; aquí se ven 2 cadenas (¿2 activas en el canal, o el RXDFE ya combinó 4→2?).
Volcados IQ locales: `captures/sparrow2-plain-{stock,alt}-*/dsp.bin`. Firmware DJI: NO al repo.

**Reconciliación con el código de la vía limpia (`framework/sdr/`, 2026-12-11):** ya existe infraestructura
(`s2_diversity.h`, `s2_mrc.c/.h`, `s2_fm_rx.c`, `fm_cvbs_demod.c`, `s2_raw_iq.h`, LUT atan2). El código
modela **G3 = 4 cadenas** (RXDFE0..3, "quadversity") y de momento hace **selección** de 1 cadena (MRC
coherente marcado TODO), con hipótesis de **sample rate = 15,36 MSPS/cadena** (⇒ responde el hilo F4.b).
Mi medición de H17 **verifica empíricamente** varios TODO(hw-verify): saturación **±1448**, intercalado en
**pares complejos** `[I,Q,...]`, cadenas **correlacionadas (~180°)** ⇒ hace falta **MRC con peso** (no solo
selección; ganancia A≈2,5×B). **Discrepancia a confirmar:** en estos volcados de `0x73200000` se ven **2
cadenas complejas**, no 4 — probablemente 2 activas en el canal capturado; falta un volcado en modo
4-cadenas para confirmar el layout completo. Estado de tests: la suite host (`test_fase2.sh`) tiene deriva
de toolchain (gcc16 `-Werror` de var sin usar en `test_fm_s8.c`; binario ucrt64 no ejecuta en Git Bash) —
entorno, no lógica; pendiente de arreglar si se retoma la vía M7.

## Hallazgo 16 (2026-12-11): el núcleo misterioso = VLIW hand-asm/emisor primitivo del tercero (no el compilador de DJI)

Análisis de estructura de paquetes y vocabulario de opcodes del núcleo misterioso (tail `0x3bc40-0x46000`)
vs código real de DJI (za530_pro-1300 `0x8000-0x30000`):

| Métrica | Núcleo misterioso | Código DJI | Injerto denso (DJI, tail) |
|---|---|---|---|
| NOP `0x3ca0` | **54,9%** | 4,2% | 0,0% |
| NOP-runs dominante | **len 4** (paquete entero vacío) | len 1 (relleno de slot) | — |
| vocab opcode único | 1067 | 12465 | 3121 |
| **entropía de opcode** | **5,80 bits** | **10,11 bits** | 8,76 bits |
| solape top-200 opcodes vs DJI | **18%** | — | alto |
| words no-NOP que son encodings válidos de DJI | **89,8%** | — | — |

**Lectura:** el núcleo usa **encodings válidos del ISA CEVA-XC** (89,8% vistos en DJI ⇒ reversearon el
ISA correctamente), pero con un patrón **primitivo**: ~1 instrucción por paquete + relleno de NOP (runs
de 4), vocabulario pobre (H=5,80 vs 10,11 de DJI) y solo 18% de solape de idioms. **Eso NO es la salida
del compilador optimizador de DJI** (ni siquiera a -O0 colapsaría el vocabulario así). Firma de
**ensamblado a mano o emisor/ensamblador propio mínimo**. El injerto denso (0% NOP, H=8,76, con strings
DJI) sí es salida del compilador de DJI (código lifteado verbatim de wa520).

**RESOLUCIÓN del "hueco negro" (cómo lo hicieron sin llaves/source/compilador de DJI):**
1. **Conocen el chip y reversearon el ISA** (NOP, formato de paquete, copy-table, 89,8% encodings válidos).
2. **Oráculo** (firma parcheada en RAM) para descifrar los dsp de DJI y **liftear verbatim** su cadena de
   sync/demod (el injerto denso ~38 KB, delta +133472, con los strings `AlgoSync*`/`ICS`/`RTK`).
3. **Escriben a mano ~19 KB de VLIW glue** (mal empacado ⇒ 55% NOP) para cablear las primitivas de DJI en
   una ruta FM→CVBS y puentear al M7.
4. **Carga con bypass de firma** en RAM.
No necesitan el compilador, el source ni las llaves de DJI. La hipótesis "firmware de ingeniería/debug" no
es necesaria: los OTA retail + oráculo + hand-asm explican todo. (Las tablas NCO seno/coseno del tail —
p.ej. `0x4dc40`, |I,Q|² ~ const — están en la parte injerto DJI, no en el núcleo propio.)

## Hallazgo 15 (2026-12-11): corrección por corpus — la cola tiene strings internos de DJI; separación código/tabla/misterio

Al grepear strings en la cola aparecen **nombres internos y mensajes de DJI**: `Pigeon SoC residual
codes`, `CP M7 Crash`, `L1C M7 Crash`, `AlgoSyncRtkBchRsSymbDet`, `ALGO_ICS_FOE`, `RTK BEACON SYNC`,
`algo_sync_prsch_*`, `MSG_L1_DSP_WIFI_DATA_CALC_REQ`. **Todos están en los 39/39 dsp de DJI** (en
`l1c`/`cp`/`ap` NO). ⇒ parte de la "cola no-DJI" del Hallazgo 14 era **artefacto del k-mer** (bloques
de 32 B que no alinean byte a byte aunque el contenido sea DJI relocalizado). **Rebajo la afirmación
"~49% autoría del tercero".** Verificado que el dump del tercero es **código, no IQ**: 2 volcados
independientes 99.76% idénticos; la zona misteriosa 100.0% idéntica entre ambos; `frac|i16|>1448=0.82`.

**Composición real de la cola (122.656 B), por bloques de 4 KB:**
- **DENSA (~0x4ac40–0x052000, ~30 KB):** ent 7+, nop 0, **con los strings de DJI**; es el **injerto DJI
  relocalizado** (coincide verbatim con wa520, delta +133472, Hallazgo 13).
- **NOP-PESADA (~0x3bc40–0x046000, ~42 KB):** 55% de words = `0x3ca0` (NOP), ~19 KB de instrucciones
  efectivas, **sin strings de DJI**; su flujo sin-NOP está en los dsp de DJI solo al **0.2%** ⇒ **no es
  recompilación byte-equivalente de código DJI que tengamos**. Este es el verdadero misterio (~19 KB
  de ops). Los strings de PHY de dron (RTK/ICS/WiFi) salen **solo en el tail, no en la base** del tercero.
- TABLAS (~4 KB, rampas/coeficientes) + ceros (~40 KB).
- Base del tercero [0:244800] = **69,7%** de za530_pro-1300 (confirma Hallazgo 12).

**Conclusión honesta:** el grueso de la cola es **código DJI** (injerto denso con sus strings); queda un
núcleo **~19 KB de VLIW NOP-pesado sin strings que no está en ningún dsp DJI** — origen aún abierto
(hipótesis en §siguiente: build de ingeniería/debug no-retail, otro producto DJI, o autoría/hand-asm
del tercero). Firmware DJI: NO al repo.

## Commits
| Hash | Asunto |
|---|---|
| `18bc14b` | docs(dsp): hallazgo 14 — la cola = injerto DJI(wa520) + runtime + ~36KB de VLIW propio del tercero |
| `7658599` | docs(dsp): hallazgo 13 — oráculo sobre wa520; ~46% de la cola es código DJI verbatim de perfil grande |
| `4d82036` | docs(sdr): DSP_ISA_RE — el "volcado descifrado del DSP" es el buffer IQ vivo del RXDFE, no código |
| `9bbc1e5` | docs(sdr): DSP_ISA_RE — el payload descifrado del DSP nunca se observó (PM privada); AP/L1C solo IPC |
| `a39486d` | docs(sdr): corregir premisa del "muro ISA" en HANDOFF_DSP_RE |
| `a4dbed7` | docs(sdr): ciphertext-diff confirma base stock+cola propia; DSP del S2 ≈ CEVA-XC (sin desensamblador público) |

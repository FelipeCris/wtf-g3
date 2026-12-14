# FM-S8 en el Cortex-M7: por qué cae con `m7-rate` y cómo sostenerlo

Bitácora del frente. Alcance: G3 `e3t_zv902`, fw `01.00.1600`, build `38460`, perfil
`za530_pro`. Rama de trabajo: worktree del agente, creada desde `main` (`276877f`).

**Punto de partida:** [primera prueba en gafas](ANALOG_FASE2_FM_STREAMING.md#primera-prueba-en-gafas-2026-12-10-g3-fw1600-build-38460-vtx-en-r7-5880-mhz).
CAPS OK, pero la sesión cae con `transport_why=m7-rate`. Último STAT: `m7_rate_hz=5216835`,
`m7_busy_permille=902`, `dma_overruns=26`, `gap_samples=2816914`, `tx_overruns=0`,
`usb_drops=0`; el host midió `bytes_per_s=3632110` con su reloj, `records=892`.
Log: `framework/sdr/build/logs/fmstatus-20261210-141644.log` (ignorado por git).

**Objetivo:** separar tres hipótesis con evidencia, añadir telemetría que dé una
respuesta inequívoca en la próxima prueba, y optimizar lo que el análisis señale.

1. (a) el discriminador no llega a tiempo real en el M7;
2. (b) la DMA del RXDFE no produce 15,36 MS/s con L1C2 + `za530_pro`;
3. (c) `XTASK_GET_TICK` no cuenta en ms.

Restricciones: sin hardware; todo cambio del hook bajo `#ifdef TARGET_G3_1400`; hook N3
byte-idéntico; fail-closed hacia la captura legada.

## Bitácora

- ✅ (inicio) Lectura de AGENTS, HANDOFF, INDEX, la bitácora de la fase 2, el hook
  (`s2_ap_hook.c`, `s2_ap_hook_fm.h`, `s2_fm_s8.h`, `s2_ap_hook.ld`), el daemon
  (`s2_fm_rx.{h,c}`) y el log de la prueba.
- ✅ **El hook que corrió en gafas es reproducible.** Compilado de nuevo en WSL con
  `arm-none-eabi-gcc` 14.2.1 y los flags de `build.sh`: `s2_ap_hook_g3.bin` 7 598 B, sha256
  `8e2d3ffa…`, igual al que cargó el bringup (`bringup-20261210-141517.log`: `7598 bytes`).
  El desensamblado que sigue es el del binario que corrió en el chip.

### Análisis de las tres hipótesis

**Dato independiente del M7: el reloj del host.** `s2_fm_rx_service` calcula `bytes_per_s`
con `now_us` del daemon (reloj del A53), en ventanas de ≥ 1 s. El último valor fue
3 632 110 B/s. La sesión entregó `records=892` (≈ 889 de datos × 8 224 B + 3 STAT + END ≈
7,32 MB). A ese ritmo, la sesión duró **≈ 2,0 s de reloj de pared**. El M7 entregó, por
tanto, **≈ 3,63 M muestras S8 por segundo real** (26 % de 15,36 M).

- ✅ **(a) El discriminador no llega a tiempo real: CONFIRMADO.** El productor entregó
  ≈ 3,63 MS/s con `m7_busy_permille=902`: la capacidad es ≈ 4,0 MS/s, es decir,
  **≈ 250 ns de pared por muestra** frente a un presupuesto de **65,1 ns** (15,36 MS/s).
  Falta un factor ≈ 3,8. Esto basta para que la sesión falle con independencia de (b) y (c).
  Desglose del coste (evidencia de código y binario):
  1. **Lectura no cacheable, una por instante.** El anillo DMA (`0x73278000`) está en la
     región MPU `R12` que añade el hook: `RASR=0x1308002b` → `TEX=001, C=0, B=0` = *Normal,
     non-cacheable*, 4 MiB (`s2_ap_hook.c:152-158`). El bucle hace un `ldr.w r6,[r1, lr, lsl #3]`
     por muestra (`0x5170e` en el desensamblado de `s2_fm_s8_demod`). Hay una medición previa
     del mismo patrón: `CMD_IQ_STREAM_I8` con `decim=1` (un `ldr` no cacheable y dos `strb`
     por instante) quedó en **4,12 MS/s "capped by uncached Cortex-M7 AXI reads"**
     (rxdfe-and-iq-streaming.md,
     §3, «Bandwidth vs CPU streaming»). Con `decim=2` dio 6,01 MB/s. Ajustando
     `t = a·lecturas + b·salidas` a las dos cifras: `a` ≈ 90 ns por lectura no cacheable. 🟡
     Es una estimación (dato de OpenDJI, sin reloj de CPU conocido); con 15,36 M lecturas/s,
     **solo leer ya costaría ≈ 1,4 s por segundo**. Sin ráfagas ni caché, la tasa completa es
     inalcanzable aunque el cálculo fuera gratis.
  2. **Cálculo.** Con `-Os`, el bucle por muestra tiene ≈ 75 instrucciones (de `0x5168c` a
     `0x517ea`): 1 `udiv`, 1 `clz`, 3 `mul/mla/mls`, 1 `ldrh` de la LUT (en ITCM, `.rodata`),
     1 `strb` y **5 accesos a la pila** (`ldr/str [sp,#…]`) por presión de registros.
  3. **Colocación.** Código y LUT en ITCM (`0x00051000`, ✅). El estado del discriminador va
     en registros. Los slots de salida (`g_fm_slot`, 128 KiB) están en `HOOK_RAM`
     `0x61180000` (LK-SRAM, región `R4` stock, atributos de caché **desconocidos**). La pila
     de la tarea la reserva `KAL_TASK_CREATE` (dirección y caché desconocidas). Ningún dato
     está en DTCM.
- 🟡 **(b) La DMA no produce 15,36 MS/s: NO SE PUEDE DECIDIR con el STAT v1, y `m7_rate_hz`
  no es evidencia a favor.** `rate_meas_hz` se calcula como `inst + avail/8`, con `avail`
  módulo el anillo (163 840 instantes = **10,67 ms** a 15,36 MS/s). El productor solo lee el
  puntero DMA una vez por pasada, y una pasada de hasta 16 bloques tarda ≫ 10,67 ms a
  250 ns/muestra. Si la DMA da más de una vuelta entre dos lecturas, esas vueltas
  **desaparecen** de la cuenta: la medida queda en `procesadas + saltos contados`, ≈ 3,6 +
  1,4 ≈ 5,0 M/s. Además, en esas condiciones el productor lee bloques que la DMA está
  sobrescribiendo (datos rasgados), lo que encaja con `color_line_pct=5` y solo 15 campos
  válidos.
  - Modelo discreto del bucle (`framework/sdr/fm_m7_loop_model.py`, nuevo). Con DMA a
    **15,36 MS/s** y 255–270 ns/muestra, el STAT v1 da `rate` **3,6–5,7 MHz**, 1–39 overruns
    en 2 s, salto medio ≈ 105 k y salida 3,54–3,57 MS/s. Es el cuadro observado (5,22 MHz,
    26 overruns, salto medio 108 343, 3,63 MS/s). La lectura es caótica: a 240–245 ns da
    15,36 MHz y a 250 ns da 8,1 MHz. Con DMA a **5,2 MS/s** el modelo da un cuadro igual de
    compatible (5,07–5,20 MHz, 19–21 overruns, salto ≈ 99–115 k), salvo `busy`, que sube a
    972–980 frente a 902 (favorece levemente a (a), pero el modelo del retardo es tosco).
  - A favor de 15,36 MS/s, sin cerrar (b): el **espaciado** de las muestras dentro de un
    bloque es 15,36 MHz. El decoder, inicializado a 15,36 MHz, enganchó H y V en el propio
    flujo FM-S8 (`valid_fields=15`, `detected_std=NTSC`) y en la ruta legada. OpenDJI midió en
    G3 1400 «`RXDFE2/3` live I/Q capture at 15.36 MSPS (`bw=4`)» y que una antena sola escribe
    muestras sin duplicar. Lo que queda abierto es si la DMA escribe **de forma continua** o
    con pausas (AnalG3N documenta pausas de 6 ms en la ruta TDD).
- ❌ **(c) El tick no es de 1 ms: DESCARTADA (±10 %).** El daemon solo juzga la tasa desde
  el **2.º STAT** (`s2_fm_rx.c:95`), y el hook emite un STAT cada ≥ 1 000 ticks, así que el
  fallo llegó tras ≥ 2 000 ticks del M7. Con los ≈ 2,0 s de pared de la sesión, 1 tick ≈
  1,0 ms. Si el tick durara 2,94 ms (lo que explicaría 15,36/5,22), el 2.º STAT llegaría a los
  ≥ 5,9 s y la media sería ≤ 1,24 MB/s, incompatible con la ventana de 3,63 MB/s de un
  productor saturado y estable. Coherente con el stock: RXDFE «ticking at 1000 Hz» y los
  retardos de `tune_5g_sync` (35 ms) medidos en vivo. La telemetría nueva lo mide de forma
  directa (ticks del M7 frente a µs del host por STAT).

**Conclusión:** el cuello de botella es el productor del M7: ≈ 3,8× por debajo del tiempo
real, y la mayor parte la pone, con toda probabilidad, la lectura no cacheable de una
palabra por instante. El `m7_rate_hz` de 5,2 MHz es un **artefacto de aliasing** y no prueba
que la DMA vaya lenta. Para la próxima prueba hacen falta: tasa DMA medida a prueba de vueltas,
reloj del M7 en ciclos, coste por fase y coste por método de lectura.

### Contrato v2, telemetría y optimización (implementado, host)

- ✅ **Decisión: versionar el contrato.** El hook responde `CAPS version=2` y pone en
  `res[7]` los bits de funciones (`S2_FM_FEAT_*`). Un daemon v1 exige `version == 1`, así que
  ante un hook nuevo vuelve a la captura legada (`caps`). El daemon v2 acepta v1 y v2 y, con
  un hook v1, se comporta como antes (`test_s2_fm_rx` 19/0 sin cambios en su hook falso).
- ✅ **STAT v2 (128 B = v1 + extensión de 64 B, `s2_fms8_stat2_t`).** El puntero DMA se lee
  **después de cada bloque**: un hueco entre lecturas es un bloque (≤ ~2 ms aun con el kernel
  lento), muy por debajo de una vuelta del anillo (10,67 ms). Con eso la cuenta de instantes
  DMA es **inmune al aliasing** (`fm_poll`). Con DWT se mide también el hueco máximo entre
  lecturas, y los huecos ≥ 6 ticks se cuentan en `lap_risk` y anulan `LAPSAFE` en la ventana.
  `rate_meas_hz` del v1 pasa a ser esta cuenta. La extensión lleva: ticks y ciclos de la
  ventana, instantes DMA, ciclos de lectura y de discriminador, peor bloque, ciclos y bytes
  de la tarea TX, `SCB->CCR` y los RASR del MPU que cubren los slots y la pila del productor
  (más la dirección de la pila).
- ✅ **DIAG (`a0=4`, solo en reposo, ~0,45 s).** Ciclos por tick (sobre 200 ticks), tasa DMA
  con sondeo de 1 tick durante 200 ticks (sin aliasing), la mayor pausa del puntero en
  5 ticks de sondeo continuo, y micro-benchmarks en ciclos/instante: `LDR` no cacheable (patrón
  v1), ráfagas `LDM` de 32 B, discriminador de referencia y rápido sobre la pila y el rápido
  sobre `HOOK_RAM`. Opcional (`a1` bit 0): lectura **cacheada**. Usa una región MPU temporal
  *write-through* de 256 KiB dentro del anillo, solo si `CCR.DC=1` y hay una región libre por
  encima de R12, invalidando por dirección (nunca por set/way). Las IRQ solo se enmascaran
  mientras se escriben los registros MPU.
- ✅ **DWT fail-closed.** Solo se toca el PPB si la tarea es privilegiada (`CONTROL.nPRIV=0`).
  CAPS solo lee (`NOCYCCNT`). START y DIAG activan `TRCENA` + `CYCCNTENA` y comprueban que el
  contador avance; si no avanza, los campos de ciclos quedan a 0 y la sesión usa ticks.
- ✅ **Bucle nuevo del productor.** Los bloques van alineados a 64 KiB: el anillo son
  20 bloques exactos, así que ningún bloque cruza el final. Tras una discontinuidad, `prev` se
  siembra con el instante anterior al bloque, que la DMA ya escribió. Cada registro lleva 8 192
  muestras, sin la muestra semilla perdida del v1, y los saltos son múltiplos exactos de 8 192
  (`parser lost == M7 gap_samples` sigue exacto). El STAT previo a END conserva los valores de
  la última ventana completa: un tramo final corto no puede disparar un `m7-rate` falso
  durante un STOP limpio.
- ✅ **Kernel rápido (por defecto) y de referencia (`START a3` bit 1, para A/B).** El rápido
  recoge un trozo de 256 instantes con `LDM` de 8 registros (32 B = 4 instantes, sin `r7`) en la
  pila y discrimina con `QSUB16` + `SSUB16/SEL` (saturación idéntica a `sat16`), `SMUAD`/`SMUSDX`
  para dot/cross, sin ramas (máscaras y `ssat #8`), 4 muestras por iteración y una escritura
  de palabra por cada 4 salidas. Es **bit-exacto con el de referencia**: 2 048 000 muestras
  realistas y saturadas, 0 diferencias y 0 discrepancias de estado (`test_fm_s8`).
- ✅ **Modo 7,68 MS/s (`START a1=7680000`, `S2_FM_FEAT_RATE_HALF`).** Promedio de dos instantes
  con `SHADD16` y un discriminador por par: la mitad de cálculo y de USB, pero **la misma
  lectura**. ❌→🟡 Hallazgo del arnés: con la desviación del sintetizador (±4 MHz + 150 kHz) la
  punta de sincronismo llega a −3,85 MHz y el salto de fase entre instantes promediados se
  envuelve (Nyquist 3,84 MHz). El H no engancha. Con ±3 MHz sí: 59,5 campos/s y H enganchado.
  **Limitación: el modo solo sirve si desviación + offset < 3,84 MHz**, y el daemon lo
  decodifica en B/N (`fm_cvbs_init(…, color=0)`). Es un respaldo, no la solución.
- ✅ **Daemon v2 (fail-closed).** Juzga desde el 2.º STAT y solo ventanas completas: sin
  `LAPSAFE` → `m7-poll`; tasa DMA fuera de ±3 % → `m7-rate`; ≥ 2 overruns DMA por ventana →
  `m7-slow` (salvo `allow_slow`, para diagnóstico). Mide con su propio reloj el **tick del M7**
  (`m7_tick_ns`, µs del host entre STAT frente a sus `tick_ms`) y la **tasa DMA**
  (`m7_dma_hz_host`): son las respuestas directas a (c) y (b). También publica `m7_cpu_mhz`,
  `m7_budget_cyc_x100`, `m7_rd_cyc_x100`, `m7_dm_cyc_x100`, `m7_tx_permille`, `m7_ccr`,
  `m7_slot_attr`, `m7_stack_attr` y `m7_stack_addr`.
- ✅ **Arnés host del hook real (`test_s2_ap_hook_fm` 58/0).** Escenario nuevo «M7 lento»: el
  productor espera 2,3 ms por bloque (~280 ns/muestra, el caso de campo). Resultado: tasa STAT
  **15,35–15,37 MHz** (la v1 daba ≈ 5 MHz en ese régimen), 342 overruns DMA contados,
  `gap_samples` del M7 = pérdidas del parser (35 971 072), salida 3,41 MS/s, `busy` 972 ‰ y
  `lap_risk=0`. DIAG en host: 15,41 MHz de DMA, 1 000 423 «ciclos» (ns) por tick.
  ❌→✅ La comprobación del lease fallaba 1 vez de cada ~4 (1 499 ms): el test mide desde el ACK
  de START y el hook arma el lease justo después de enviarlo. Se admite ±5 ms.

### Ruta asm del M7 probada de verdad y kernel sin división

- ✅ **La ruta del M7 se ejecuta, no solo la portable.** Los tests host compilan los
  respaldos en C de `s2_fm_s8.h`; el M7 usa asm en línea (`QSUB16`, `SSUB16`+`SEL`, `SHADD16`,
  `SHSUB16`, `SMUAD`, `SMUSDX`, `SSAT`, `LDM`). `test_fm_s8_m7.c` es un binario Thumb-2
  freestanding (`-mcpu=cortex-m7`, solo syscalls Linux EABI) que corre en **qemu-arm** (modo
  usuario, WSL) y compara esa ruta con la referencia: 10/0. Una mutación (sin `SEL`, `SMUSD` en
  vez de `SMUSDX`) da 5 fallos, y cambiar el índice x/y del núcleo asm da 760 391 diferencias:
  el test detecta errores reales. `test_fase2.sh` lo ejecuta si hay `qemu-arm`.
- ✅ **El gather `LDM` pasa a `s2_fm_s8.h` (`s2_fm_gather`)**, con respaldo en C. El hook lo usa
  y qemu lo prueba (palabra 0/1, longitud exacta, sin escribir de más).
- 🟡→✅ **Kernel exacto `fast`: ~64 instrucciones por muestra.** GCC `-O2` con desenrollado ×4
  (bucle de `fm_kernel_fast`): 257 instrucciones por 4 muestras, 4 `UDIV` y 27 accesos a pila
  por presión de registros. Es solo ≈ 15 % menos que el v1 (~75 + la lectura no cacheable);
  la ganancia grande de este kernel está en la lectura (ráfagas `LDM` en lugar de un `LDR` no
  cacheable por instante).
- ✅ **Kernel `lut6` sin división (`START a3` bit 2, `-FmKernel lut`).** Tabla atan2 de 64×64
  (`s2_fm_atan2_lut6.h`, 4 KiB en ITCM, generada por `gen_fm_lut6.py`, centro del bin y
  entrada 0 = vector nulo). `SHSUB16` quita el DC y divide por 2 (sin caso de saturación; a atan2
  no le importa la escala), normaliza `(|dot|, |cross|)` con un `CLZ` a 6 bits e indexa. El
  núcleo de tasa completa es **Thumb-2 escrito a mano** (`s2_fm_lut6_core`, 36 instrucciones por
  muestra con el bucle, sin `UDIV` ni pila), bit-exacto con su cuerpo C en qemu (768 000
  muestras). Con entrada desalineada o `n % 4 != 0` cae al cuerpo C (probado).
  Calidad en host: exacto en el 76,2 % de 2 M pares aleatorios, error máximo 3 LSB y RMS
  0,49 LSB (exacto: 96 %, 1 LSB, ~0,2). Sesgo de tono 0,22 LSB a 2,5 MHz. De punta a punta:
  PSNR de luma igual que i16 (27,25 / 26,14 / 26,83 dB), RGB frente a i16 44–46 dB, color en
  NTSC y PAL a 25 dB. ❌ **Límite:** a 12 dB las líneas con burst son las mismas (95 %), pero
  el *flag* final de color se pierde. Por eso no es el kernel por defecto.
- ✅ **7,68 MS/s con registros llenos.** A media tasa, un registro cubre 16 384 instantes
  (alineados a 128 KiB): la tarea TX sigue juntando slots de 8 224 B en escrituras de 64 KiB.
  Antes habrían sido 4 128 B por escritura.
- ✅ **Cargador.** `s2_ap_bringup.py` copia `(tamaño + 0xfff) & ~0xfff` al ITCM: 18 432 B se
  copian como 0x5000 B, dentro de la ventana libre de 24 KiB (`0x51000..0x56fff`, el linker la
  impone). La `.bss` crece a 202 560 B de 256 KiB de `HOOK_RAM`.

### Modelo de ciclos (margen esperado; no es una medición)

`framework/sdr/fm_m7_cycle_model.py` acota cada kernel para un reloj `f` y una latencia de
lectura no cacheable `L` desconocidos: `ciclos/instante = CPI · instrucciones + lectura`,
con instrucciones contadas en el desensamblado del bucle. El v1 hace una lectura `L` por
instante; con gather, una ráfaga de 32 B por cada 4 instantes, `(L + 3·2)/4`. El productor
dispone del ~85 % del núcleo. Capacidad en MS/s (× tiempo real con ese 85 %):

| f MHz, L ns, CPI | presupuesto ciclos/inst. | v1 | fast | lut6 | fast/2 | lut6/2 |
|---|---|---|---|---|---|---|
| 400, 90, 0,7 ★ | 26,0 | 4,5 (0,25×) | 7,1 (0,39×) | 11,0 (0,61×) | 11,6 (0,64×) | 16,4 (0,91×) |
| 400, 60, 1,0 ★ | 26,0 | 4,0 (0,22×) | 5,5 (0,30×) | 9,0 (0,50×) | 9,6 (0,53×) | 14,7 (0,81×) |
| 600, 90, 0,7 | 39,1 | 5,6 (0,31×) | 9,9 (0,55×) | 14,7 (0,81×) | 15,4 (0,85×) | 20,8 (1,15×) |
| 800, 90, 0,7 | 52,1 | 6,4 (0,36×) | 12,3 (0,68×) | 17,6 (0,98×) | 18,4 (1,02×) | 24,0 (1,33×) |
| 1000, 60, 0,7 | 65,1 | 8,9 (0,49×) | 16,1 (0,89×) | 23,6 (1,31×) | 24,8 (1,37×) | 32,9 (1,82×) |

★ = combinaciones compatibles con lo medido en el v1 (≈ 4,0 MS/s de capacidad).

🟡 **Lectura:** si el M7 corre a ~400 MHz (lo que sugiere la calibración con `L` de 60–90 ns),
**ningún kernel llega a 15,36 MS/s**. El mejor candidato es `lut6` a 7,68 MS/s (0,8–0,9×),
seguido de `lut6` completo (0,5–0,6×). Con ≥ 800 MHz, `lut6` y `fast/2` llegan. El modelo
supone dual-issue (CPI 0,7–1,0) y ráfagas `LDM` eficaces sobre memoria *Normal
non-cacheable*. Nada de eso está medido: **DIAG responde las tres incógnitas** (`f`, coste
real de `LDR` frente a `LDM` y ciclos de cada kernel) y calcula `diag_fits_*` con el presupuesto
real.

### Prueba en gafas (para Felipe)

Requisitos (los mismos de la primera prueba): la 2.ª G3, fw 01.00.1600 (build 38460), perfil
`za530_pro` (O4 Pro emparejada), un VTX analógico encendido en R7 (5880 MHz) a 1–3 m,
PowerShell **como administrador**, el harness del loader preparado
(`Test-LoaderOnHardware.ps1 -Phase enable-adb` y `-Phase permissive`; permissive se repite tras
cada reinicio) y el compositor `analog-compositor` configurado. **Todo lo del chip de radio es
volátil:** apagar y encender las gafas vuelve a stock. Si el coordinador aún no integró la rama
en `main`, usa la ruta del worktree en `$rf`.

1. **Variables y conexión.**
   ```powershell
   $rf = '<REPO_ROOT>\framework\sdr\Invoke-AnalogRfG3.ps1'
   & '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' devices
   ```
   Esperado: una línea `<serie>  device`. **Parada** si sale `unauthorized` u `offline`:
   reconecta el USB y repite `enable-adb`.
2. **Compilar (solo PC).** `& $rf -Phase build`. Esperado: `s2_ap_hook_g3.bin 18432 B
   sha256=9a4aa083054cba17`, `s2_sdr_daemon 187096 B sha256=db8bb82650809483` y `build OK`.
   Si recompilas otro commit, los hashes cambian; lo que importa es `build OK`.
3. **Comprobación sin cambios.** `& $rf -Phase preflight`. **Parada** si termina en `PARADA:`.
4. **Subir binarios.** `& $rf -Phase deploy`. Esperado: `OK (sha256 …)` en los tres.
5. **Cargar el hook (volátil).** `& $rf -Phase bringup -Yes`. Esperado: `copy 0x5000 B`,
   `L1C2 continuous RX lock applied` y `bringup OK: hook vivo`. **Parada** ante cualquier
   `PARADA:`: apaga y enciende las gafas.
6. **CAPS (solo lectura, daemon parado).** `& $rf -Phase fmcaps`. Esperado: `FM-S8 CAPS OK
   version=2 … features=N` y el mensaje `el hook ofrece FM-S8 v2`. `features` es un número
   decimal: **223** = privilegiado + DWT; **255** = además D-cache activa; **207** =
   privilegiado sin contador de ciclos; **143** = tarea no privilegiada. Sin DWT, los campos de
   ciclos salen a 0, pero la prueba sigue valiendo para tasas y tick. Si dice `version=1`,
   el chip tiene el hook viejo: repite los pasos 2, 4 y 5.
7. **DIAG (el dato clave, daemon parado, ~0,5 s).** `& $rf -Phase fmdiag -Antenna 1`. Se
   guarda en `framework\sdr\build\logs\fmdiag-*.log` y se resumen las líneas de veredicto.
   Qué significa cada valor:
   - `diag_cpu_mhz_if_1ms_tick`: reloj del M7 (MHz) si el tick es de 1 ms (el paso 10 lo
     confirma con el reloj del PC).
   - `diag_dma_hz_ticks` y `diag_dma_hz_cycles`: tasa real de la DMA, contada sin aliasing.
     **≈ 15 360 000 (±1 %)** → la DMA va a tasa completa: la hipótesis (b) queda descartada.
     **≈ 5 200 000** → (b) confirmada: la DMA no da la tasa.
   - `diag_dma_still_max_us`: la pausa más larga del puntero DMA en 5 ms de sondeo continuo.
     < 100 → escritura continua; ~1 000 → el puntero avanza a saltos de 1 ms (normal);
     ≥ 5 000 → hay pausas (TDD): anótalo.
   - `diag_rd_ldr_cyc_x100` frente a `diag_rd_ldm_cyc_x100`: ciclos ×100 por instante leyendo
     con un `LDR` no cacheable (v1) o con ráfagas `LDM`. Si `ldm` es claramente menor, las
     ráfagas funcionan.
   - `diag_dm_ref/fast/lut6/fast_half/lut6_half_cyc_x100`: ciclos ×100 del discriminador
     (los `_half`, por instante de entrada). `diag_dm_fast_ram_cyc_x100` compara la pila con
     `HOOK_RAM`: si es mucho mayor, `HOOK_RAM` no es memoria rápida.
   - `diag_budget_cyc_x100`: ciclos disponibles por instante a 15,36 MS/s.
     `diag_need_*_cyc_x100`: lo que necesita cada camino. **`diag_fits_*=1`** → ese kernel o
     tasa cabe con el 85 % del núcleo. Con esto eliges el kernel de los pasos 9–11.
   - `diag_dcache`, `diag_slot_attr`, `diag_stack_attr`: estado de la D-cache y atributos MPU
     (RASR: `TEX`, `C` y `B` en los bits 21:19, 17 y 16) de los slots y de la pila.
   **Parada** si dice `FM-S8 DIAG NO`: el hook no es el nuevo (repite 2, 4 y 5).
8. **(Opcional) Lectura cacheada.** `& $rf -Phase fmdiag -Antenna 1 -FmDiagCached`. Esta opción
   cambia por un instante una región MPU libre para medir `diag_rd_cached_cyc_x100`. Si sale
   `not-run`, la D-cache está apagada o no hay región libre. Si las gafas se cuelgan, apaga y
   enciende (todo es volátil) y no repitas este paso.
9. **Sesión con el kernel exacto, sin vuelta atrás automática** (para medir 10 s aunque no
   llegue a tiempo real):
   ```powershell
   & $rf -Phase start -Transport fm -FmKeepSlow
   & $rf -Phase tune -Freq 5880 -Band R -Ch 7 -Antenna 1
   & '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' shell 'tail -5 /data/local/tmp/wtfg3/sdr-daemon.log'
   ```
   Esperado en el log: `FM-S8 stream up: session=<n> reader=poll`. Si aparece
   `FM-S8 not started (fail-closed, legacy capture): <razón>`, anota la razón y salta al paso 13.
10. **Medir 10 s.** `& $rf -Phase fmstatus -Samples 10` (se guarda en
    `build\logs\fmstatus-*.log`, ahora con todas las claves `m7_*`). Qué mirar:
    - `m7_tick_ns` ≈ **1 000 000** (±2 %) → tick de 1 ms: la hipótesis (c) queda descartada
      también en el chip. Un valor muy distinto (p. ej. 2 940 000) confirma (c).
    - `m7_dma_hz_host` ≈ **15 360 000** → tasa DMA medida con el reloj del PC: (b) descartada.
      Debe coincidir con `diag_dma_hz_ticks`.
    - `m7_rate_hz` (ahora sin aliasing), `m7_lapsafe=1` y `m7_lap_risk=0`.
    - `m7_cpu_mhz`, `m7_budget_cyc_x100` frente a `m7_rd_cyc_x100` + `m7_dm_cyc_x100`: si la
      suma supera el presupuesto, el M7 no llega. Eso es (a), cuantificado.
    - `dma_overruns`: si crece cada segundo, el M7 va por detrás (con `-FmKeepSlow` la sesión
      sigue; sin esa opción el daemon vuelve a legacy con `m7-slow`).
    - `m7_tx_permille` (CPU de la tarea USB) y `m7_tx_bytes_per_s`; `fields_per_s`,
      `color_locked` y `color_line_pct`.
11. **Repetir 9–10 con el kernel que DIAG marque como `fits`.** Antes de cada variante:
    `& $rf -Phase stop`. Por orden de preferencia:
    - `& $rf -Phase start -Transport fm -FmKernel lut -FmKeepSlow` (sin división, aproximado);
    - `& $rf -Phase start -Transport fm -FmKernel lut -FmRate 7680000 -FmKeepSlow` (respaldo
      B/N; solo sirve si desviación + offset del VTX < 3,84 MHz, si no el H no engancha);
    - `& $rf -Phase start -Transport fm -FmRate 7680000 -FmKeepSlow` (exacto a media tasa).
    En cada una: `tune` como en el paso 9 y luego `fmstatus -Samples 10`. Éxito =
    `dma_overruns` estable, `m7_dma_hz_host` ≈ 15,36 M, `fields_per_s` ≈ 60 (NTSC) o 50 (PAL).
12. **(Opcional, A/B con la primera prueba).** `& $rf -Phase stop`, luego
    `& $rf -Phase start -Transport fm -FmKernel ref -FmKeepSlow`, `tune` y `fmstatus -Samples 10`.
    Si (a) es la causa: `m7_dma_hz_host` ≈ 15,36 M con `dma_overruns` creciendo, mientras el
    `m7_rate_hz` v1 decía 5,2 M.
13. **Ver la imagen** con la variante que haya quedado estable: `& $rf -Phase show`. Anota si
    hay color, si es fluida y si es nítida. Si alguna variante no tiene overruns, quita
    `-FmKeepSlow` y repite para comprobar que la sesión se mantiene sin vuelta a legacy.
14. **Cierre.** `& $rf -Phase hide`, `& $rf -Phase stop` y `& $rf -Phase restore -Yes` (o
    apagar y encender). Para el informe: `framework\sdr\build\logs\` (fmdiag, fmstatus,
    bringup) y la salida de
    `& '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe' shell 'cat /data/local/tmp/wtfg3/sdr-daemon.log'`.

Si durante `fmstatus` vuelve a salir `adb.exe: no devices/emulators found` (pasó en la primera
prueba), reconecta el USB, comprueba `devices` y repite `fmstatus`: el daemon sigue corriendo y
`analog.status` conserva la última telemetría.

### Estado y pendiente

- ✅ Hipótesis separadas con evidencia: (a) confirmada, (b) abierta (la tasa v1 es aliasing),
  (c) descartada (±10 %, por reloj del host).
- ✅ Telemetría a prueba de aliasing (STAT v2, DIAG) y fail-closed (`m7-poll`, `m7-rate`,
  `m7-slow`; un daemon v1 rechaza el hook v2).
- ✅ Optimizaciones en host y qemu: lectura en ráfagas, kernel exacto sin ramas, kernel LUT en
  asm (~36 instrucciones), 7,68 MS/s con registros llenos.
- 🟡 Pendiente en gafas: DIAG + `fmstatus` con cada kernel. Si DIAG da ~400 MHz y ningún
  `fits` es 1 a tasa completa, lo siguiente es un núcleo asm para `lut6/2` (hoy en C, 18,8
  instrucciones por instante) y, si `diag_rd_cached` mejora a `ldm`, una región MPU cacheable
  para el anillo durante la sesión.

## Commits

| Hash | Asunto |
|---|---|
| `f51b6dc` | docs(sdr): abrir bitacora FM-S8 m7-rate |
| `f580c89` | docs(sdr): veredicto m7-rate -- M7 lento (a), tasa v1 con aliasing (b abierta), tick 1 ms (c descartada) |
| `9cf94a1` | wip(sdr): hook FM-S8 v2 -- STAT 128 B, DIAG, kernel rapido LDM+DSP, 7,68 MS/s (solo G3) |
| `b19cb62` | test(sdr): arnes host del hook v2 -- STAT2 lap-safe, kernel ref/fast, 7,68 MS/s, M7 lento, DIAG |
| `12e9a8d` | feat(sdr): kernel rapido bit-exacto (SSUB16+SEL), daemon v2 (STAT2, DIAG, m7-slow/m7-poll) y tests |
| `47c9876` | docs(sdr): bitacora m7-rate -- contrato v2, telemetria, kernel rapido y resultados host |
| `1ecdb41` | feat(sdr): daemon --fm-diag/--fm-kernel/--fm-rate/--fm-keep-slow y fase fmdiag en Invoke-AnalogRfG3 |
| `38ded50` | test(sdr): ejecutar la ruta asm del M7 (QSUB16/SEL/SMUAD/SMUSDX/LDM) bajo qemu-arm |
| `a188d37` | feat(sdr): kernel LUT sin division (tabla atan2 64x64 en ITCM) con nucleo asm M7 de ~36 instr/muestra |
| `84a4954` | feat(sdr): registros de 8192 muestras tambien a 7,68 MS/s (coalescencia TX) y modelo de ciclos del M7 |
| `ff46331` | docs(sdr): bitacora m7-rate -- kernel LUT, qemu, modelo de ciclos y prueba en gafas |
| `3ee62da` | docs(sdr): enlazar el analisis m7-rate desde la bitacora de fase 2 y el HANDOFF |
| (este commit) | docs(sdr): bitacora m7-rate -- tabla de commits completa |

**Resultados finales en host** (runner `wsl -d Ubuntu -- bash framework/sdr/test_fase2.sh`,
ALL GREEN): `test_s2_usb_stream` 234/0, `test_fm_s8` 86/0, `test_s2_fm_rx` 40/0,
`test_s2_ap_hook_fm` 62/0, `test_fm_s8_m7` (qemu) 10/0, `test_fm_cvbs` con las cifras de la
línea base, VOP 219/0, shareram 43/0 ×2, selftest 9/9. Hook N3 **byte-idéntico**
(`e0388fc9…`). Binarios (`-Phase build`): `s2_ap_hook_g3.bin` 18 432 B, sha256
`9a4aa083054cba178c53ff2cd48efd2cb2f890b2e47aa459f9d85075c0f128a0`; `s2_sdr_daemon`
187 096 B, sha256 `db8bb826508094836d092f5bab3e06d868826cceef1b8ae1dab25383a012eaaa`
(NDK r25c, 0 avisos, 0 indefinidos).

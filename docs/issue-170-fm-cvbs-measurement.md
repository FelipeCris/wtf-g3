# Aporte para issue #170 — "analog measurement log + PAL test plan"

> Texto listo para postear en el issue #170. Todo es **método y datos propios**: nuestro
> decodificador FM→CVBS (`framework/sdr/fm_cvbs_demod.{h,c}`), sus arneses de prueba en host
> y las mediciones de nuestra cadena (receptor Sparrow2 por hook en RAM → demod en el AP).
> Sin binarios ni firmware. Leyenda: ✅ confirmado · 🟡 parcial / a confirmar.

---

## Contexto: nuestra cadena coincide con vuestra arquitectura

Igual que vuestro mod Analog FPV, demodulamos **FM→CVBS en el AP (Linux)**, no en el DSP.
Nuestra ruta: hook en la RAM del Cortex-M7 del Sparrow2 captura I/Q del RXDFE → discriminador
FM → decodificador CVBS línea a línea (sincronismo, luma, croma PAL/NTSC) en el A53. Por eso
el **método de medición** debería ser directamente reutilizable para vuestro "measurement log"
y vuestro "PAL test plan". Procedencia: `docs/temas/ANALOG_FASE2_FM_STREAMING.md`,
`docs/temas/V2_CVBS_DECODER_VALIDACION.md`, `docs/temas/ANALOG_RF_BRINGUP_G3_1600.md`.

## 1. Método de medición FM→CVBS (lo que registramos por campo)

Métricas que proponemos para el "measurement log", todas calculables en host sobre la salida
del decodificador frente a una referencia:

- **Enganche de sincronismo:** flancos `hsync` aceptados por campo, `vsync` detectados,
  líneas/campo (debe alternar 312/313 en PAL entrelazado, 262/263 en NTSC), `missed_hsync`,
  y nº de **resyncs** del decodificador (readquisición tras pérdida de lock).
- **Luma:** **PSNR** y **NCC** (correlación normalizada) del fotograma de luma frente a la
  referencia, tras ajuste de ganancia/offset; desalineo residual en px/líneas.
- **Croma:** **% de líneas con burst de color detectado**, `color_locked` (bool), ángulo de
  tono residual (°) y **correlación de croma** U/V frente a la referencia, saturación relativa.
- **Coste de CPU:** ns por muestra y ms por campo (y fracción de núcleo a 50/60 campos/s).
- **Discriminador FM** (si medís el paso I/Q→banda base): error en LSB frente a `atan2` exacto
  (1 LSB = π/128 rad); % de aciertos exactos; sesgo por tono en el rango ±7 MHz.

### Discriminador entero (sin coma flotante) — por si os sirve en el AP

Usamos un discriminador `atan2` por LUT de 257 entradas (1 UDIV + 1 CLZ, sin ramas largas),
pensado para correr barato en el M7 o en el A53:
- En 2.000.000 de pares aleatorios (|z| de 4 a 32767): **96,06 % exacto**, error **máx ±1 LSB**.
- Sesgo medio máx por tono (−7..+7 MHz, con DC): **0,341 LSB**; con seguimiento de DC el RMS
  cae de 16,14 a **0,33 LSB**. Un barrido −6..+6 MHz en 1 ms se sigue con **≤1 LSB**.
- Procesar en bloques da resultado **idéntico bit a bit** a procesar en un solo bloque.

## 2. Vectores y datos de prueba propios (sintéticos, reproducibles)

Nuestro arnés `test_fm_cvbs` genera señal **sintética** FM-S8 y comprueba el decodificador de
punta a punta. Todo generado por nosotros (sin captura ajena), así que es seguro de compartir
como banco. Cifras de referencia (host x86, un hilo):

| Caso sintético | Campos | Color | % líneas con burst | PSNR luma |
|---|---|---|---|---|
| NTSC 25 dB | 7/7 | sí | 100 % | 27,27 dB |
| NTSC 12 dB | 7/7 | sí | 95 % | 26,15 dB |
| PAL 625/50 entrelazado 25 dB | 7/7 | sí | 89 % | 26,80 dB (sube a 27,62 con el fix de color PAL) |
| NTSC 25 dB, 3 registros perdidos | 6/7 | sí | 100 % | 27,26 dB |

- Barras NTSC decodificadas correctas: roja RGB ~(219,21,28), azul ~(17,20,213).
- **Coste del discriminador:** ~4 ns/muestra en x86. **Coste del decodificador CVBS completo:**
  ~8,6–9,0 ns/muestra (≈2,7 ms por campo PAL, ≈2,4 ms por campo NTSC) en x86 → ~7× tiempo real.
  Estimación A53 (×3–5, **sin medir en gafas**): 7,9–13,8 ms/campo PAL CVBS; sumando el
  discriminador, ~11,6–19,9 ms/campo frente a 20 ms disponibles (**cabe, pero justo**).

### Hallazgos de robustez PAL que os pueden ahorrar tiempo ✅

Al validar PAL con señal real encontramos tres fallos que no aparecían con señal sintética
"perfecta". Los apuntamos porque es muy probable que os afecten igual (demod FM→CVBS en el AP):

1. **Adquisición de línea con norma forzada + flujo continuo.** Si fijáis PAL y la línea nominal
   coincide exacta con la real, el "flywheel" da la vuelta cada línea y un pulso fuera de la
   ventana de fase se rechaza **siempre** → nunca engancha. En modo AUTO no pasa (arranca con
   geometría NTSC y la fase deriva hasta entrar). Solución: un **modo "stream/continuo"** que
   relaja la ventana de readquisición. (En NTSC no se observa.)
2. **Signo de V en PAL.** Es fácil invertir V (verde/magenta en vez de azul/amarillo) y que los
   tests sintéticos no lo pillen si solo comprueban tono en NTSC y "líneas con burst" en PAL.
   Recomendación: **test de color PAL con barras rojas/azules** que verifique el signo.
3. **Identificación de la conmutación PAL (línea±V) frágil con jitter real.** Con ±1 muestra de
   jitter en el flanco de sync, la votación del signo por producto vectorial entre bursts de
   líneas consecutivas se va casi a la mitad al revés. Lo resolvimos **desrotando el burst
   anterior por la fase de subportadora de su línea** (avance exacto en muestras hasta el
   siguiente inicio de línea) y arrastrando la paridad entre campos (invirtiéndola cuando el
   campo cerrado tuvo un nº impar de líneas). Tras el fix: color correcto en **~99 % de líneas**.

## 3. Plan de prueba PAL / NTSC / multi-TX (propuesto)

### A. Banco reproducible en host (sin hardware, sin VTX)
- Generador sintético NTSC 525/59.94 y **PAL 625/50 entrelazado** con: conmutación de V continua
  entre campos, subportadora continua, **jitter ±1 muestra** por inicio de línea, y burst/croma
  atenuados (−4 a −6 dB). Criterios por campo: ≥270 líneas con color, barras rojo→rojo y
  azul→azul, paridad PAL saturada, PSNR luma objetivo.
- Barridos: SNR (25 / 12 / 7 dB equivalentes), tasa de muestreo (15,36 y 7,68 MS/s), pérdida de
  bloques (huecos de secuencia) y tamaño de trozo (64 … 65536 muestras) — en nuestro banco el
  resultado es invariante al troceado.

### B. En gafas con un solo VTX (banco)
- VTX analógico a potencia mínima (25 mW / pit) con antena, a 1–3 m, canal conocido
  (p. ej. Raceband R7 = 5880 MHz). Registrar el "measurement log" (§1) durante ≥60 s.
- **NTSC y PAL reales:** nuestro PAL real solo lo validamos con captura de banco; **NTSC real en
  el aire y PAL real en el aire son huecos abiertos** en los dos proyectos. Buen objetivo común.
- Auto-detección de norma: tiempo hasta el primer campo limpio en frío (en nuestro banco: primer
  `vsync` a 7–28 ms; primer campo PAL con color estable al 3.er campo, 47–68 ms).

### C. Multi-TX (varios transmisores a la vez) — hueco en ambos proyectos
- Dos o más VTX en canales distintos de la misma banda; medir: tiempo de cambio de canal,
  rechazo del canal adyacente, suelo de ruido por canal (barrido de 47 canales), y si la
  co-canal degrada el enganche de sincronismo. Registrar el log §1 por canal.

## 4. Qué NO incluimos / a confirmar 🟡

- **Validación de color PAL con señal real (tandas t1/t2/t3):** la hicimos contra capturas
  CVBS cuya **procedencia es un dispositivo de terceros**, no nuestra. Por limpieza (clean-room)
  **no la aportamos**; queda marcada 🟡 para que el coordinador decida. El **método** y los
  **vectores sintéticos** (§1, §2) sí son 100 % nuestros y se comparten sin reparo.
- La mitad "real en el aire" de PAL y NTSC (fuera de banco) no está medida por nosotros; se
  propone como prueba conjunta.
- Las cifras de A53 son **estimadas**, no medidas en gafas (`dsp_us_per_field` pendiente).

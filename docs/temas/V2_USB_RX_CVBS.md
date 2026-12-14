# V2 — ¿El payload USB `0x88` es CVBS? Formato de muestra y reconstrucción de imagen

> Frente de análisis **estático** (sin hardware) sobre las 3 tandas ya capturadas en
> `framework/sdr/build/usbrx/{t1,t2,t3}/` (360 bloques de 32.768 B, carpeta ignorada).
> Parte de `docs/temas/V2_USB_RX_ANALISIS.md` (f17570a) y **verifica/corrige** lo preliminar.
> El desglose del transporte lo lleva `docs/temas/V2_USB_RX_TRANSPORTE.md` (otro frente).
> Certeza: ✅ confirmado · 🟡 hipótesis/parcial · ❌ descartado.

## Método
- Python 3.12 puro (`python -I`); **no hay numpy/PIL/scipy** en este PC ⇒ FFT radix-2 propia e
  imágenes escritas a mano. Scripts de trabajo en la carpeta ignorada
  `framework/sdr/build/usbrx/_cvbs/` (`common.py`, `s1.py`…); imágenes en
  `framework/sdr/build/usbrx/img/` (ignorada, **no** se suben).
- No se re-capturó nada.

## Paso 1 — Enmarcado real del bloque y formato de muestra

### ✅ La cabecera útil es de **64 B**, no 32, y hay una cola que **no** es vídeo
Medido en los 360 bloques (`_cvbs/s1.py`):

| Offset | Contenido | Evidencia |
|---|---|---|
| `0x00` | `u32` contador de bloque (+1 por bloque) | Δ=1 en las 3 tandas |
| `0x04` | magic `FMS1` | |
| `0x08` | copia del contador | |
| `0x0c` | `u32` marca de tiempo, **+2 por bloque** (unidades de 0,5 ms) | Δ=2 |
| `0x10` | `u16` sub-índice 0..9 (cíclico) · `0x12` `u16` nº de trama (sube cada 10 bloques) | |
| `0x20` | `u32` = **15.360** (`0x3c00`) = nº de muestras del bloque | constante |
| `0x24` | `u32` = **15.360.000** (`0xea6000`) = **frecuencia de muestreo en Hz** | constante |
| `0x28` | `u32` = `0xf5c3` (62.915) 🟡 sin identificar · `0x2c` `u32` = 10 🟡 | constantes |
| `0x30`/`0x34`/`0x38` | marca de tiempo +2, contador, 2º contador | |
| `0x3c` | magic `APt1` | |
| **`0x40`** | **15.360 muestras `int16` LE = 30.720 B** | ver abajo |
| `0x7840` (30.784) | magic `MOT1` + 1.980 B de **otra sección** (no vídeo) | `4d4f5431…` en los 3 |

⇒ **El offset de la primera muestra es 64 (`0x40`)** y solo hay **15.360 muestras válidas** por
bloque (1 ms exacto a 15,36 MS/s). Los 1.984 B finales (`MOT1`) son otra cosa y **hay que
excluirlos**: contienen valores de rango completo (±32.767) que contaminaron la estadística
preliminar.

### ❌ Corregido: "std≈799" y "autocorrelación en 972/988/1004"
- El std≈799 (679–843 según tanda) sale de mezclar la cola `MOT1` y parte de la cabecera con las
  muestras. Solo la sección `APt1`: **std≈101–108, rango −261…+298** (≈10 bits efectivos).
- Los picos 972/988/1004 eran sobre el payload con cabecera+cola incluidas (bloque de 16.384
  palabras, no 15.360), lo que desplaza la línea. El periodo real se afina en el Paso 2.

### ✅ Formato: `int16` LE **real** (un solo canal), no IQ, no 8 bit
- Pares e impares tienen estadística idéntica (t1: media −5,7 / std 104,5 en ambos) ⇒ no es I/Q
  intercalado ni dos canales distintos.
- LSB activo al 49 %, ~520–545 valores distintos ⇒ no son muestras de 8 bit empaquetadas.
- **Por qué dominan `0x00`/`0xff` (~48 %):** la señal ocupa solo ±300, así que el **byte alto** de
  cada `int16` es casi siempre extensión de signo (`0x00` para ≥0, `0xff` para <0): 95 % de los
  bytes altos son `00`/`ff`. No es relleno ni blanking.

### ✅ Espectro = vídeo compuesto en banda base con **croma PAL**
PSD promediada (48 ventanas Hann de 4.096, `_cvbs/s2.py`), idéntica en las 3 tandas:
- Energía concentrada en baja frecuencia con **armónicos de 15,6 kHz** (picos en 0,015 / 0,030 /
  0,045 / 0,064 MHz…): estructura de línea de vídeo.
- **Pico estrecho en 4,43 MHz** (bins 4,425–4,444 MHz; banda 4,32–4,56 MHz a −12…−18 dB del total,
  ~15 dB sobre el suelo vecino) ⇒ **subportadora de croma PAL presente** (no es solo luma).
- Joroba menor en **~6,5 MHz** (−33…−36 dB). ❌ No es audio: es el alias del segundo armónico de
  croma (`fs − 2·fsc` = 6,4928 MHz), ver `V2_USB_RX_ANALISIS.md` §Subportadora de audio.
- Caída suave hasta Nyquist (7,68 MHz), sin espejo ⇒ señal real muestreada, coherente con "no IQ".

## Paso 2 — Sincronismos, periodo de línea, niveles y continuidad (`_cvbs/s3.py`, `s4.py`)

Sobre las 15.360 muestras de cada bloque concatenadas (120 bloques = 120 ms = 6 campos por tanda),
con un paso-bajo de 7 muestras para quitar la croma y un umbral a media altura del sync.

### ✅ Sincronismos PAL de libro
| Medida | Valor medido | PAL nominal |
|---|---|---|
| Ancho del sync horizontal | 68–76 muestras (moda 72–73) = **4,7 µs** | 4,7 µs |
| Pulsos de igualación | 34–39 muestras = **2,4 µs** | 2,35 µs |
| Pulsos anchos de vertical | 416–421 muestras = **27,3 µs**, **5 por campo**, a media línea | 27,3 µs, 5 |
| Separación entre campos | **312,50 líneas** exactas (p. ej. t1: 109,00 / 421,50 / 734,00…) | 312,5 |
| Pulsos por tanda | 1.920 = 1.830 H + 60 igualación + 30 anchos, sin ninguno espurio | |

La alternancia entero / `,50` de la posición del vertical es el **entrelazado** (campo 1 / campo 2).

### ✅ Periodo de línea exacto: **983,032 muestras**
Ajuste lineal de los 1.830 flancos de sync de cada tanda (posición sub-muestra):

| Tanda | Periodo (muestras) | fH | Residuo RMS / máx |
|---|---|---|---|
| t1 | 983,03206 | 15.625,126 Hz | 0,61 / 1,25 |
| t2 | 983,03183 | 15.625,130 Hz | 0,50 / 2,10 |
| t3 | 983,03142 | 15.625,136 Hz | 0,73 / 1,67 |

Nominal a 15,36 MS/s: 983,04 (15.625 Hz). La diferencia (+8 ppm) es el desajuste entre el reloj de
la cámara/VTX y el del receptor. Coincide con las "~983 muestras por línea" del decodificador.
**Un bloque = 15,625 líneas**, por eso la línea no cae alineada con el bloque.

### ✅ Continuidad entre bloques: las líneas cruzan el límite sin romperse
- Contador de bloque sin saltos en las 3 tandas (Δ=1 en los 359 pasos).
- En los 113–119 cruces de límite de bloque por tanda, el salto del residuo del sync respecto a la
  recta es **0,12–0,19 muestras RMS**, igual que entre líneas cualesquiera (0,11–0,13). Máximo
  aislado 1,7 muestras en t2 (ruido de una línea, no una discontinuidad: la fase no queda desplazada).
- ⇒ Quitando la cabecera de 64 B **y** la cola `MOT1` de 1.984 B, las 15.360 muestras de bloques
  consecutivos forman **un flujo continuo sin pérdidas ni solapes**.

### ✅ Niveles (unidades int16, por línea con burst; 1.819 líneas por tanda)
| Tanda | Punta de sync | Blanking (pórtico posterior) | Amplitud de sync | Burst (pico) | Blanco nominal (7/3·sync) | Pico activo p95 / máx |
|---|---|---|---|---|---|---|
| t1 | −207,6 ± 10,7 | −79,7 ± 10,9 | 127,9 ± 4,8 | 43,9 ± 1,7 | +298 sobre blanking | 335 / 340 |
| t2 | −217,0 ± 8,8 | −88,0 ± 8,4 | 128,9 ± 4,1 | 41,1 ± 1,9 | +301 | 334 / 341 |
| t3 | −224,9 ± 13,2 | −85,8 ± 16,6 | 139,1 ± 8,0 | 36,0 ± 2,0 | +325 | 330 / 334 |

- Polaridad normal (sync hacia abajo). Escala ≈ **0,43 cuentas/mV** (128 cuentas ↔ 300 mV).
- El blanco medido (330–340 sobre blanking) cae en 1,0–1,1× el nominal ⇒ relación sync/vídeo 3:7 correcta.
- El nivel absoluto **flota ±10–17 cuentas** de línea a línea (acoplo en alterna / contenido) ⇒ un
  decodificador debe **fijar el negro por línea** en el pórtico posterior (es lo que se hizo aquí).
- 🟡 Burst a ~0,65–0,70× de lo nominal respecto al sync (≈ −3 dB): la alta frecuencia llega atenuada.

### ✅ Croma PAL confirmada (no es solo luma)
- Demodulando a 4.433.618,75 Hz, el burst del pórtico posterior está a **±135°** de su referencia y
  **alterna de signo en 1.805 de 1.805 pares de líneas** consecutivas en las 3 tandas ⇒ *swinging
  burst* de PAL (en NTSC no alterna; sin croma no habría burst).

## Paso 3 — Imagen reconstruida ✅ VALIDADA

Imágenes en `framework/sdr/build/usbrx/img/` (ignorada, no se suben), por tanda `t1`/`t2`/`t3`:
- `<t>_raster_all_lines.png` (983 × 1.873): **todas** las líneas apiladas con periodo fijo 983,032 y
  sin corrección por línea. Resultado: la franja de sync y el pórtico son **columnas verticales
  rectas** de arriba abajo durante los 120 ms; se ven 6 campos seguidos con su intervalo vertical.
- `<t>_frame_luma.png` y `<t>_frame_color.png` (768 × 576): **cuadro completo** tejiendo campo 1
  (líneas 23–310) y campo 2 (336–623), 52 µs activos, negro fijado por línea, y decodificación PAL
  (referencia de fase y conmutación de V a partir del burst, ganancia de croma normalizada al burst).

Descripción (revisadas visualmente):
- **Se reconoce la imagen sin ambigüedad.** t1: cámara FPV gran angular viendo un monitor encendido,
  una segunda pantalla con un paisaje de bosque (azul/amarillo en color) y cables; t3: la cámara
  tapada de cerca (tonos rojos/piel), con zonas verdes en el borde.
- **OSD del dron legible** en las 3 tandas: `DISARMED`, `CRASH FLIP SWITCH`, `10MW`, `ANGL`,
  `R:7:400`, `AOS 5R`, voltajes de batería y cronómetro ⇒ es exactamente el vídeo del dron en R7.
- Sincronismos alineados, entrelazado correcto (texto del OSD nítido al tejer los dos campos),
  colores naturales tras normalizar la ganancia con el burst. Ruido moderado de enlace FM.

### ✅ Contraste con el frente de transporte
`docs/temas/V2_USB_RX_TRANSPORTE.md` (5837e71, 923d07a) llega por su cuenta al mismo recorte
`[64, 30784)` y a la misma continuidad; la tabla de offsets de cabecera del Paso 1 quedó alineada
con la suya (la primera versión de esta bitácora los tenía desplazados +4 B desde `0x20`). La cola
tiene además un registro `DCB1` en 30.816. Ninguna medida de señal de este documento depende de eso.

## Conclusión
- ✅ **Confirmado: el payload es CVBS PAL-B/G-like (625/50, entrelazado, con croma a 4,43 MHz)
  ya demodulado, muestreado a 15,36 MS/s, `int16` LE real, un canal.** No es IQ, no son muestras de
  8 bit y no son datos ya decodificados.
- ❌ Descartado: IQ intercalado; 8 bit empaquetado; relleno `0x00/0xff`; cabecera de solo 32 B;
  bloque lleno de muestras (hay cola `MOT1`).
- Receta mínima para consumirlo: de cada bloque de 32.768 B tomar `[0x40, 0x40+30.720)`, concatenar
  en orden de contador, y tratarlo como CVBS a 15,36 MS/s (≈983,03 muestras/línea).

## Pendiente
- 🟡 Identificar los campos `0x28` (`0xf5c3`) y `0x2c` (10) de la cabecera y el contenido de la
  sección `MOT1` (frente de transporte, `docs/temas/V2_USB_RX_TRANSPORTE.md`).
- ❌ Joroba de ~6,5 MHz: descartada como audio (alias de 2·fsc), `V2_USB_RX_ANALISIS.md`.
- 🟡 Medir la subportadora desde el avance de fase del burst (aquí se usó la nominal). Estimación
  independiente por el alias de 2·fsc: ~4.433.655 Hz (`V2_USB_RX_ANALISIS.md`).
- Los scripts (`common.py`, `s1`–`s4.py`) están en la carpeta ignorada `_cvbs/`; si se quiere una
  herramienta versionada, promover `s4.py` a `framework/sdr/` (decisión del coordinador).
- No verificado en hardware: todo es análisis de 3 capturas de 120 ms de una sola sesión (R7, PAL).

## Commits
| Hash | Asunto |
|---|---|
| 540e55b | docs(v2-usb-rx-cvbs): enmarcado real (cabecera 64 B, 15.360 muestras, cola MOT1), int16 real, croma 4,43 MHz |
| 97cc976 | docs(v2-usb-rx-cvbs): sincronismos PAL, periodo 983,032, continuidad entre bloques, niveles e imagen validada |
| `ee62248` | docs(v2-usb-rx-cvbs): offsets de cabecera corregidos (0x20/0x24/0x28/0x2c) y contraste con transporte |

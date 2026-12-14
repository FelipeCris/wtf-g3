# V2 — Transporte y cabecera del flujo USB RX (`FMS1`) (2026-12-12)

> Frente de análisis **estático** (sin hardware) sobre los 360 bloques de
> `framework/sdr/build/usbrx/{t1,t2,t3}/` (carpeta ignorada; los `.bin` no se suben).
> Parte de [`V2_USB_RX_ANALISIS.md`](V2_USB_RX_ANALISIS.md) (commit `f17570a`).
> La señal de vídeo la interpreta el frente [`V2_USB_RX_CVBS.md`](V2_USB_RX_CVBS.md); aquí solo
> transporte. Certeza: ✅ confirmado · 🟡 hipótesis/parcial · ❌ descartado.
> Método: Python puro (`python -I`), scripts de trabajo en `framework/sdr/build/usbrx_tr/` (ignorada).

## TL;DR para el frente CVBS (offset de muestra)

- ✅ **Las muestras ocupan `[64, 30784)` de cada bloque**: 30.720 B = **15.360 muestras `int16` LE**.
- ✅ Todo lo demás es transporte: cabecera `[0, 64)` y cola `[30784, 32768)` (1.984 B). **La cola no
  es señal**: descartarla antes de concatenar.
- ✅ Para reconstruir el flujo: `muestras = b[64:30784]` de cada bloque, concatenadas por orden de
  `counter` (`u32` en el offset 0). 1 bloque = 1 ms = 15.360 muestras a 15,36 MS/s.
- ✅ Sin bloques perdidos en ninguna tanda (120 counters contiguos cada una).

## Mapa del bloque (32.768 B)

| Rango | Tamaño | Contenido |
|---|---|---|
| `[0, 48)` | 48 B | Cabecera `FMS1` (trama) |
| `[48, 64)` | 16 B | Sub-cabecera `APt1` (magic al final, en 60) |
| `[64, 30784)` | 30.720 B | **Muestras**: 15.360 × `int16` LE |
| `[30784, 30816)` | 32 B | Registro `MOT1` (metadatos por bloque) |
| `[30816, 30864)` | 48 B | Registro `DCB1` (metadatos por bloque) |
| `[30864, 32764)` | 1.900 B | Residuo estático del búfer (no es señal en vivo) |
| `[32764, 32768)` | 4 B | Copia final del `counter` |

✅ Solo existen 4 magics ASCII, siempre en el mismo offset en los 360 bloques: `FMS1`@4, `APt1`@60,
`MOT1`@30784, `DCB1`@30816. Ninguno se repite dentro de un bloque ⇒ **no hay multiplexado ni
transporte anidado con periodo propio**: son **registros de longitud fija en posiciones fijas** que
envuelven un único payload de muestras.

## 1. Cabecera `FMS1` `[0, 48)` — validada en los 360 bloques

| Off | Tipo | Valor observado | Significado |
|---|---|---|---|
| 0 | u32 | 540306… / 582346… / 620761… | ✅ `counter` de bloque (+1 por bloque) |
| 4 | char[4] | `FMS1` | ✅ magic de trama |
| 8 | u32 | = off 0 | ✅ copia del `counter` (360/360) |
| 12 | u32 | `2·counter + 0xFD4F18A6` | ✅ marca de tiempo del **inicio** del bloque, en ticks de **0,5 ms** (ver §3) |
| 16 | u16 | 0…9 | ✅ índice de sub-bloque dentro de la trama de 10 (cíclico, +1 por bloque) |
| 18 | u16 | 14…26 / 122…134 / 892…903 | ✅ número de trama de 10 ms, **módulo 1024** (ver §3) |
| 20 | u32 | 0 | 🟡 constante (¿flags/canal?) |
| 24 | u32 | 1 | 🟡 constante (¿nº de canales/versión?) |
| 28 | u32 | 0 | 🟡 constante |
| 32 | u32 | 15360 | ✅ **muestras por bloque** (= 30.720 B / 2) |
| 36 | u32 | 15360000 | ✅ **frecuencia de muestreo en Hz** (15,36 MS/s ⇒ 1 bloque = 1 ms) |
| 40 | u32 | 62915 (`0xF5C3`) | 🟡 constante sin identificar (≈0,96 en Q16) |
| 44 | u32 | 10 | 🟡 constante sin identificar (coincide con los 10 sub-bloques por trama) |

Corrige la nota previa "cabecera de 32 B": hasta la primera muestra hay **64 B**.

### Sub-cabecera `APt1` `[48, 64)`

| Off | Tipo | Valor | Significado |
|---|---|---|---|
| 48 | u32 | = `ts`(off 12) + 2 | ✅ marca de tiempo del **final** del bloque (= inicio del siguiente) (360/360) |
| 52 | u32 | = `counter` | ✅ copia (360/360) |
| 56 | u32 | = `counter` + 4373 | ✅ 2º contador, desfase constante en las 3 tandas (otra etapa que arrancó 4373 bloques antes) |
| 60 | char[4] | `APt1` | ✅ magic, **pegado a la primera muestra** |

🟡 No se puede distinguir si los 12 B previos pertenecen a `APt1` (registro con magic al final) o a
`FMS1` y `APt1` es solo un marcador de 4 B de "inicio de payload". A efectos prácticos da igual:
aparece **una vez por bloque**, en offset fijo, y delimita el inicio de las muestras (64).
❌ Descartado que `APt1` sea un transporte anidado o un multiplexado con periodo propio dentro del
payload: 360/360 ocurrencias en el offset 60 y ninguna otra.

## 2. Cola `[30784, 32768)`

### Registro `MOT1` `[30784, 30816)` (offsets relativos)

| +Off | Tipo | Valor | Significado |
|---|---|---|---|
| +0 | char[4] | `MOT1` | ✅ magic |
| +4 | u32 | = `ts` (off 12) | ✅ copia (360/360) |
| +8 | u32 | = `counter` | ✅ copia (360/360) |
| +12, +14 | 2×s16 | t1: −8…11 / −13…11; t2: −134…57 / −45…51; t3: −18…9 / −15…7 | 🟡 par de medidas con signo, cambian en cada bloque (más dispersas en t2) |
| +16 | u32 | t1: 2922 fijo; t2: 3208→3214 (de 2 en 2, cada ~35 bloques); t3: 3508 fijo | 🟡 contador acumulado de eventos (crece entre tandas) |
| +20 | u16 | = sub-bloque (off 16) | ✅ copia (360/360) |
| +22 | u16 | = trama (off 18) | ✅ copia (360/360) |
| +24 | u8 | t1: 3; t2: 1/0; t3: 0 | 🟡 estado/modo |
| +25…+27 | u8×3 | `EC 05 D1` | 🟡 constante |
| +28 | u32 | 1 | 🟡 constante |

### Registro `DCB1` `[30816, 30864)` (offsets relativos)

| +Off | Tipo | Valor | Significado |
|---|---|---|---|
| +0 | char[4] | `DCB1` | ✅ magic |
| +4 | u8 | `0x0F` | 🟡 constante |
| +5…+7 | u8×3 | t1 `37 80 1F`; t3 `07 E0 1F`; t2 variable | 🟡 bits de estado (estables en t1/t3, cambiantes en t2) |
| +8, +9 | u8, u8 | t1 7/7; t3 103/103; t2 102/138/139 | 🟡 mismo valor duplicado (357/360 iguales) |
| +10 | u8 | 4, 8, …, 64 | ✅ fase de un ciclo de **16 bloques** (sube 4 por bloque; en t1/t3 es función exacta del contador de +36 mod 16; irregular en t2) |
| +11 | u8 | 0 (1 en 3 bloques de t2) | 🟡 |
| +12, +14 | u16, u16 | `0xFFFF`/`0x7FFF`, 4…21 | 🟡 |
| +16, +18 | u16, u16 | = (+12, +14) | ✅ duplicado exacto (360/360) |
| +20…+26 | 4×u16 | cambian en cada bloque (p. ej. t1: 1636…2047 y 643…1055) | 🟡 4 medidas por bloque |
| +28…+34 | 4×u16 | 26289…32367 | ✅ se actualizan **cada 16 bloques** exactos en t1/t3 (índices 8, 24, 40…), al reiniciar la fase de +10; 🟡 significado |
| +36 | u32 | = `counter` − 1048 | ✅ 3er contador, desfase constante en las 3 tandas |
| +40 | u32 | 1 | 🟡 constante |
| +44 | u32 | 0 | 🟡 constante |

🟡 `MOT1` y `DCB1` son **etiquetas de registro por bloque** (telemetría del emisor sobre ese
milisegundo). Los nombres no están resueltos y no se asigna semántica sin respaldo del código del
emisor. t2 se distingue de t1/t3 en casi todos los campos de estado (misma captura, otro momento).

### Residuo `[30864, 32764)` y copia final

- ✅ `[32764, 32768)` = copia del `counter` (360/360).
- ✅ `[30864, 32764)` (1.900 B) **no es señal en vivo**: solo existen **5 contenidos distintos**,
  seleccionados por `counter mod 5`, cada uno idéntico byte a byte en sus 72 apariciones a lo largo
  de las 3 tandas (~80 s). 🟡 Interpretación: el emisor rota **5 búferes** de 32.768 B y solo
  reescribe `[0, 30864)` y los 4 B finales; el resto es contenido antiguo de cada búfer.

## 3. Continuidad y cadencia

- ✅ **Counter contiguo, sin saltos**: t1 540306…540425, t2 582346…582465, t3 620761…620880
  (120/120 cada una, ningún incremento ≠ 1). Las tres copias internas y los contadores de `APt1`
  (+4373) y `DCB1` (−1048) coinciden en los 360 bloques.
- ✅ **Marca de tiempo = función exacta del counter**: `ts = 2·counter + 0xFD4F18A6`, con la misma
  constante en las 3 tandas ⇒ +2 por bloque, tick de **0,5 ms** (500 µs). No aporta información
  independiente del counter (no mide jitter de llegada).
- ✅ **Trama/sub-bloque**: `(counter − (trama·10 + sub)) mod 10240 = 7681` en las 3 tandas ⇒ el
  número de trama da la vuelta en **1024** (un módulo 2048 no cuadra t2→t3). Estructura
  1024 tramas × 10 sub-bloques × 1 ms (2 ticks por sub-bloque).
- ✅ **Cadencia real ≈ 1 ms/bloque**: entre tandas, 42.040 bloques en 42.085 ms y 38.415 en
  38.429 ms según el reloj del PC de `manifest.txt` (≈999 bloques/s). Dentro de una tanda el reloj
  del PC no sirve (120 bloques llegan en ráfagas en 189–350 ms: es la latencia del canal de captura).
- ✅ **El flujo de muestras es continuo entre bloques**: el salto `|x[último] − x[primero del
  siguiente]|` tiene la misma distribución que el paso interior (medianas 10/33/42 frente a
  12/23/34), y la correlación a un periodo de línea (lag 982) es igual a caballo del límite que en
  el interior (0,80/0,82/0,76 frente a 0,78/0,81/0,75). 🟡 Esta prueba no excluye por sí sola un
  deslizamiento de muy pocas muestras; lo respalda que 15.360 muestras × 1 bloque/ms = la frecuencia
  declarada en la cabecera.
- Nota aritmética (sin interpretar la señal): con 15.360.000 Hz declarados, una línea de 15.625 Hz
  son 983,04 muestras ⇒ **un bloque no contiene un número entero de líneas** (15,625 líneas/bloque);
  la fase de línea se arrastra de un bloque al siguiente.

## 4. Respuesta a "¿anidado, multiplexado o etiquetas?"

✅ **Etiquetas de registro.** Un bloque = 1 trama `FMS1` de tamaño fijo con: cabecera (64 B incl.
marcador `APt1`), **un único payload contiguo de 15.360 muestras**, y dos registros de metadatos de
longitud fija (`MOT1`, `DCB1`) más relleno. No hay longitudes variables, ni varios flujos
intercalados, ni sub-tramas periódicas dentro del payload.

## 5. Pendiente

- Semántica de los campos 🟡 de `MOT1`/`DCB1` y de las constantes 62915 y 10 de la cabecera
  (requiere el código del emisor/lector o capturas en estados controlados: sin señal, otro canal,
  NTSC). Comprobar si 15360/15360000 cambian con la norma.
- Qué hace el lector con la cola: verificar en `the third-party framework-analog-host --reader` si usa `MOT1`/`DCB1`.
- Comportamiento ante pérdida (ninguna tanda tiene saltos) y vuelta del `ts` de 32 bits.
- Tandas más largas (≥ 10 s seguidos) para ver la vuelta de trama 1023→0 dentro de una misma tanda.

## Commits

| Hash | Asunto |
|---|---|
| `5837e71` | docs(v2-usb-rx): mapa del bloque FMS1 y offset de muestra [64,30784) |
| `923d07a` | docs(v2-usb-rx): desglose de cabecera FMS1/APt1, cola MOT1/DCB1 y continuidad |

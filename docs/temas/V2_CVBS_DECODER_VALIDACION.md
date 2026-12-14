# V2 — Validación de nuestro decodificador CVBS (`fm_cvbs_demod`) contra señal real `FMS1`

> Frente **solo host/PC** (sin gafas, sin secretos). Banco: las 3 tandas ya capturadas en
> `framework/sdr/build/usbrx/{t1,t2,t3}/` (360 bloques de 32.768 B; carpeta ignorada, no se suben).
> Formato del bloque: [`V2_USB_RX_TRANSPORTE.md`](V2_USB_RX_TRANSPORTE.md); señal:
> [`V2_USB_RX_CVBS.md`](V2_USB_RX_CVBS.md). Salidas pesadas (PNG, volcados) en la carpeta ignorada
> `framework/sdr/build/cvbsval/`.
> Certeza: ✅ confirmado · 🟡 hipótesis/parcial · ❌ descartado.

## Objetivo

Saber si la **mitad A53** de la cadena analógica propia (sincronismo + luma + croma PAL de
`framework/sdr/fm_cvbs_demod.{h,c}`) engancha y reconstruye imagen con **señal real**, y a qué coste
de CPU, usando el flujo `FMS1` (CVBS PAL ya demodulado, 15.360 muestras `int16` LE por bloque a
15,36 MS/s) como banco reproducible.

## Paso 0 — Formato de los bloques (antes de escribir el driver)

- ✅ **360/360 bloques cumplen el formato documentado**: 32.768 B, `FMS1`@4, `APt1`@60, `MOT1`@30784,
  `DCB1`@30816, `u32`@32 = 15360, `u32`@36 = 15360000. Contadores contiguos en las 3 tandas
  (t1 540306…540425, t2 582346…582465, t3 620761…620880). Rango del payload `[64, 30784)`:
  t1 −272…+280, t2 −259…+289, t3 −266…+298. Comprobación propia en Python (`python -I`), coincide
  con los dos frentes anteriores.

## Paso 1 — Contrato de entrada del decodificador (lectura de código)

- ❌ **`fm_cvbs_process_i16` no consume el formato `FMS1`.** Su contrato
  (`framework/sdr/fm_cvbs_demod.h`) es «interleaved signed 16-bit **I/Q pairs** (count = number of
  complex samples)» y su cuerpo (`fm_cvbs_demod.c`, `fm_cvbs_process_i16`) aplica un **discriminador
  FM** (`atan2(cross, dot)` entre pares consecutivos) antes de la etapa CVBS. El payload `FMS1` es
  **un solo canal real ya demodulado** (✅ `V2_USB_RX_CVBS.md` Paso 1), así que darle esas muestras
  equivale a tratar muestras pares/impares de vídeo como I y Q y volver a discriminar. Se mide
  igualmente en el Paso 2 para dejar el número.
- ✅ La etapa CVBS (`process_baseband_sample` → `decode_scanline`) trabaja sobre un escalar en
  **radianes/muestra**. La única entrada pública que salta el discriminador es
  `fm_cvbs_process_fm_s8` (`int8`, unidades de π/128 rad/muestra). No existe entrada para banda base
  real `int16`.

## Paso 2 — Driver offline y primera pasada (decodificador **sin tocar**, `c7b2b65`)

Driver: `framework/sdr/fms1_cvbs_offline.c` (C11, sin dependencias; PNG propio sin zlib). Lee
`rx-<seq>-32768.bin`, valida magics/contador, concatena `[64, 30784)`, alimenta el decodificador en
trozos (por defecto 15.360 muestras = 1 bloque = 1 ms, como llega por USB) y vuelca cada campo
(`fb` 640×288 y `fm_cvbs_blit_640x360`) a PNG. `--trace` da una fila por línea activa.

```
cd framework/sdr
gcc -std=c11 -O2 -Wall -Wextra -Werror fm_cvbs_demod.c fms1_cvbs_offline.c -o build/cvbsval/fms1_cvbs_offline.exe
build/cvbsval/fms1_cvbs_offline.exe build/usbrx/t1 --mode s8 --std pal --stream 1 --out build/cvbsval/t1 --reps 20
```

Compilado con gcc 16.2.0 (MSYS2 UCRT64, x86-64), `-O2`. Modos de entrada:
- `iq`: `fm_cvbs_process_i16` literal (pares de muestras como I/Q).
- `s8`: muestras ÷ 3 redondeadas a `int8` → `fm_cvbs_process_fm_s8` (salta el discriminador; es la
  misma entrada que usan nuestros transportes FM-S8 y RAW1). Con ÷3 no recorta ninguna muestra y el
  sync mide ~0,99 rad (escala parecida a la de los tests sintéticos).

Esperado por tanda: 1.843.200 muestras = 120 ms = **1.875 líneas, 6,00 campos** PAL.

| Tanda | Modo | Campos | `hsync` | `vsync` | Líneas/campo detectadas | Líneas con color | Resultado |
|---|---|---:|---:|---:|---|---:|---|
| t1 | `iq`, auto | 2 | 2 | 0 | — | 170 (falsas) | ❌ basura, sin enganche |
| t2 | `iq`, auto | 4 | 124 | 4 | 167 / 184 | 163 (falsas) | ❌ basura |
| t3 | `iq`, auto | 3 | 18 | 2 | 121 / 77 | 333 (falsas) | ❌ basura |
| t1 | `s8`, auto | 5 | 1.694 | 6 | 423, 314, **312, 313, 312** | 9 de 1.521 | ✅ engancha; ❌ sin color |
| t2 | `s8`, auto | 6 | 1.726 | 6 | 105, **313, 313, 312, 313, 312** | 2 de 1.661 | ✅ engancha; ❌ sin color |
| t3 | `s8`, auto | 6 | 1.776 | 6 | 177, 314, **312, 313, 312, 313** | 0 de 1.660 | ✅ engancha; ❌ sin color |

- ❌ **Modo `iq` (la llamada tal como pedía la tarea): no engancha y la imagen es ruido**
  (`build/cvbsval/t1_iq_auto_field01_blit640x360.png`). Confirma el Paso 1: no es un problema de
  offset, de tasa ni de norma, sino de **tipo de dato** (banda base real tratada como I/Q).
- ✅ **Modo `s8`: el sincronismo engancha en las 3 tandas.** 6/6 verticales detectados, campos de
  312/313 líneas alternos (entrelazado PAL), ~309–310 flancos H aceptados por campo (el resto son
  líneas del intervalo vertical que cubre el volante), 288/288 líneas activas dibujadas por campo y
  `missed_hsync=0` al final. La auto-detección pasa de NTSC a PAL en el **primer vertical**; el
  primer campo limpio a 288 líneas sale tras el 2.º vertical (27–48 ms desde el arranque en frío).
- ✅ **Imagen reconocible e igual a la referencia** (`build/cvbsval/t1_s8_auto_field03_blit640x360.png`
  frente a `build/usbrx/img/t1_frame_color.png`): monitor, segunda pantalla, cables y el OSD
  (`DISARMED`, `CRASH FLIP SWITCH`, `10MW`, `R:7:400`, `AOS 5R`) legibles. Comparación numérica de
  luma contra el campo equivalente de la referencia (script `build/cvbsval/compare.py`, ignorado):
  **NCC 0,993, PSNR 30,4 dB** tras ajuste de ganancia/offset, desalineado **+1 px / 0 líneas**
  (campo 2) y +1 px / +1 línea (campo 1). Ganancia de luma 0,90 respecto a la referencia (el
  decodificador usa blanco = 2,5×sync; la referencia 7/3×sync).
- ❌ **Color: no se detecta** (0–9 líneas con color de ~1.600). Diagnóstico en el Paso 3.

### ❌ `--std pal` forzado **sin** modo continuo no adquiere línea (7 de 10 fases de arranque)

Barrido del arranque (`--skip` 0…900 muestras, t1, `s8`):

| `--skip` | 0 | 100 | 200 | 300 | 400 | 500 | 600 | 700 | 800 | 900 |
|---|---|---|---|---|---|---|---|---|---|---|
| PAL forzado, `stream=0`: `hsync` en 120 ms | 27 | 27 | 27 | 27 | **1.856** | 28 | 28 | **1.855** | **1.855** | 27 |
| PAL forzado, `stream=1` | 1.847 | 1.847 | 1.847 | 1.847 | 1.856 | 1.847 | 1.847 | 1.855 | 1.855 | 1.846 |

- ✅ Causa (ya descrita en un comentario de `process_baseband_sample`): con la línea nominal igual
  a la real, el volante da la vuelta cada línea exacta y un pulso que cae fuera de la ventana de
  fase se rechaza siempre. En `auto` no pasa porque arranca con la línea NTSC (976,2 muestras) y la
  fase deriva 6,8 muestras por línea hasta entrar en la ventana.
- ✅ **No requiere cambio en el decodificador:** `fm_cvbs_enable_stream_mode()` lo resuelve (10/10
  fases) y **nuestros dos transportes continuos ya lo llaman** (`s2_fm_rx.c:234`,
  `s2_raw_rx.c:208`). 🟡 No lo llaman el camino legado por ráfagas del daemon
  (`s2_sdr_daemon.c:1025`) ni `framework/mods/mods/analog-video/analog_video.c:1111`: con PAL
  forzado y flujo continuo quedarían expuestos. Configuración validada desde aquí:
  **`fm_cvbs_init` + `fm_cvbs_enable_stream_mode` + `fm_cvbs_set_std`**.

## Paso 3 — Por qué no hay color (diagnóstico con números)

### ✅ Causa 1: el *color killer* PAL está 1–2,5 dB por encima del burst real
Amplitud² del burst que mide el decodificador por línea (`--trace`, líneas enganchadas, PAL forzado
+ modo continuo), frente al umbral `min_amp2 = 0.0055` de `decode_scanline`:

| Tanda | p1 | p50 | p99 | máx | Suelo sin burst (correlador a 3,58 MHz, p50 / máx) |
|---|---:|---:|---:|---:|---|
| t1 | 0,00406 | **0,00453** | 0,00500 | 0,00628 | 0,00025 / 0,00053 |
| t2 | 0,00349 | **0,00407** | 0,00477 | 0,00505 | 0,00017 / 0,00050 |
| t3 | 0,00272 | **0,00310** | 0,00357 | 0,00381 | 0,00014 / 0,00038 |

- El burst está en **todas** las líneas y es muy estable, pero cae justo debajo del umbral: 0,82× /
  0,74× / 0,56× de 0,0055. Cuadra con la cuenta: burst real 44/41/36 cuentas sobre sync 128/129/139
  (`V2_USB_RX_CVBS.md`: ~−3 dB respecto al nominal) ÷ 2,5 → 0,137…0,104 del tramo de vídeo; × 0,603
  (el FIR de vídeo `[0.16, 0.68, 0.16]` a 4,43 MHz) × ~0,87 (la ventana 5,3–7,8 µs empieza antes que
  el burst) → 0,072…0,054 → amp² 0,0052…0,0030.
- El umbral 0,0055 equivale a un burst a 0,70× del nominal (−3,1 dB) **después** de la atenuación del
  propio decodificador: solo pasa un burst sin ninguna pérdida de alta frecuencia en el enlace.
- 🟡 Consecuencia añadida: el ACC (`chroma_gain = 0.40/amp`, tope 3,8) pediría 6,0 / 6,3 / 7,2 en
  estas tandas; con el tope actual el color saldría al 64–53 % de saturación.

### ✅ Causa 2: V invertido en PAL (error de signo, nunca cubierto por los tests)
Con el umbral bajado en una **copia experimental** (`build/cvbsval/demod_exp*.c`, ignorada) entran
286–287 de 288 líneas por campo con color, pero los tonos salen mal (verde/magenta en vez de
azul/amarillo, `build/cvbsval/t1_expB_field01_blit640x360.png`). Ajuste por mínimos cuadrados de la
croma nuestra contra la de la referencia (`build/cvbsval/uvfit.py`, t1):

```
[U_nuestro]   [+0,66  −0,09] [U_ref]
[V_nuestro] = [+0,16  −0,84] [V_ref]      ⇒ U bien, V con el signo cambiado
```

- Causa en el código: `ref_v` demodula **−V** (por eso NTSC usa `v_gain = -chroma_gain`), pero la rama
  PAL usaba `v_gain = +pal_v_sign * chroma_gain`. Con el signo de línea bien identificado, V sale
  invertido en todas las líneas.
- Por qué no se vio antes: `test_fm_s8.c` solo comprueba el tono en NTSC
  (`if (!v->pal && snr >= 20.0)`); en PAL solo cuenta líneas con burst.

### ✅ Causa 3: la identificación de la conmutación PAL (signo de V por línea) es frágil con señal real
`decode_scanline` vota el signo con el producto vectorial entre el burst de la línea actual y el de
la anterior, y solo vota si están a ~90° (`-0.45 < dot < 0.45`). La fase del burst se mide respecto
al **inicio de línea en muestras** y la subportadora PAL avanza 283,7516 ciclos por línea: con
líneas separadas 983 muestras el avance es 266,4°, que con el ±90° de la conmutación da ~0° o ~180°
(`dot` ≈ ±1, **no vota**). Solo vota con separación 984 (avance 10,3°, voto correcto) o 982
(162,5°, voto **invertido**).

Medido en las capturas (copias instrumentadas con el resto del arreglo aplicado, para aislar la
regla de voto; pares de líneas consecutivas con burst):

| Identificación | Tanda | Pares | Votan | A favor de la mayoría | En contra |
|---|---|---:|---:|---:|---:|
| Regla de voto original | t1 | 1.598 | 259 (16 %) | 153 | **106 (41 %)** |
| Regla de voto original | t2 | 1.690 | 249 (15 %) | 147 | **102 (41 %)** |
| Regla de voto original | t3 | 1.690 | 222 (13 %) | 133 | **89 (40 %)** |
| Con el burst anterior avanzado `w_sc × line_len` | t1 / t2 / t3 | 1.598 / 1.690 / 1.690 | **100 %** | 1.598 / 1.690 / 1.690 | **0** |

- El jitter de ±1 muestra del flanco de sync (0,5–0,7 RMS, `V2_USB_RX_CVBS.md`) hace que casi la
  mitad de los pocos votos vayan al revés: margen neto de ~8 votos por campo.
- Además el contador de línea se reinicia en cada vertical y los campos alternan 312/313 líneas: la
  paridad «línea par ↔ +V» **se invierte cada cuadro**. Con ~8 votos netos por campo el contador de
  mayoría (±16) no re-converge: `pal_parity_score` al final de cada campo = 10, 16, 7, −2, 6.
- Los tests sintéticos (`test_fm_synth.h`) usan campos fijos de 312 líneas y periodo exacto 983,04
  sin jitter: solo aparecen separaciones 983/984, así que nunca ejercitaron ninguno de los dos efectos.

## Paso 4 — Arreglo en `fm_cvbs_demod.c` (acotado a la rama PAL) y test

Cambio (`281bf14`, +24/−8 líneas, sin tocar firmas públicas ni la ruta NTSC):

1. `v_gain` PAL = `-pal_v_sign * chroma_gain` (Causa 2).
2. El burst anterior se guarda **avanzado por la fase de subportadora de su línea**
   (`w_sc * line_len`, la distancia exacta en muestras hasta el siguiente inicio de línea) y solo se
   compara con la línea inmediatamente anterior (`pal_prev_line == y - 1`) (Causa 3).
3. En el vertical, si el campo cerrado tuvo un número impar de líneas, se invierte el signo de
   `pal_parity_score`: la paridad se arrastra entre campos sin re-converger (Causa 3).
4. *Color killer* PAL `0.0055 → 0.0012` (entre el suelo sin burst ≤ 0,0005 y el burst real más
   bajo, 0,0027) y techo del ACC PAL `3.8 → 8.0` (Causa 1).

Ablación sobre t1 (cada variante = arreglo completo menos una parte; croma contra la referencia):

| Variante | Líneas con color | Paridad al final de campo | Tono | Correlación de croma | Saturación / ref |
|---|---:|---|---:|---:|---:|
| Original | 4 / 1.620 | — | — | — | 0 |
| Solo umbral + techo ACC | 1.605 | 10, 16, 7, −2, 6 | +139° | 0,86 | 0,78 |
| Todo menos (1) signo de V | 1.605 | ±16 estable | +139° | 0,86 | 0,78 |
| Todo menos techo ACC | 1.605 | ±16 estable | 0,0° | 0,97 | 0,57 |
| **Arreglo completo** | **1.605** | **±16 estable** | **+0,1°** | **0,97** | **0,86** |

- 🟡 En t1 «todo menos (2) des-rotación» da la misma imagen que el arreglo completo, porque (3)
  mantiene la paridad una vez adquirida; (2) se justifica por la tabla de votos de la Causa 3 (con
  un 41 % de votos en contra la adquisición inicial depende de la suerte).

**Test host nuevo: `TEST19` en `framework/sdr/test_fm_cvbs.c`.** Genera PAL 625/50 **entrelazado** en
banda base (FM-S8), con la conmutación de V continua entre campos, subportadora continua, jitter de
±1 muestra en cada inicio de línea y burst/croma atenuados; decodifica en modo continuo y exige, en
cada campo tras la adquisición, barra roja roja y barra azul azul (también en las primeras líneas
del campo), ≥ 270 líneas con color y paridad saturada.

| Caso | Decodificador anterior (`c7b2b65`) | Con el arreglo |
|---|---|---|
| burst nominal, jitter | ❌ rojo = (27,140,10), azul = (97,0,125) | ✅ rojo (200,23,23), azul (18,18,195) |
| burst −4,4 dB, jitter | ❌ gris (76,76,76): sin color | ✅ rojo (192,26,27), azul (19,19,185) |
| burst −6 dB, sin jitter | ❌ gris: sin color | ✅ rojo (184,30,30), azul (21,21,175) |

- ✅ **Regresión completa** `wsl -d Ubuntu -- bash framework/sdr/test_fase2.sh`: **ALL GREEN** antes y
  después (234/0, 86/0, 40/0, 62/0, 35/0, 27/0, qemu 10/0, VOP 219/0, hook N3 byte-idéntico). Cifras
  NTSC idénticas; en el PAL sintético la PSNR de luma sube de 26,85 a 27,62 dB. Logs en
  `build/cvbsval/fase2_{base,fix,final}.log` (ignorados).
- ✅ `fm_cvbs_demod.c` sigue compilando *freestanding* para aarch64 (NDK r25c clang,
  `-mcpu=cortex-a53 -O3 -ffreestanding -fno-builtin`, 0 símbolos indefinidos).

## Paso 5 — Resultado con el arreglo, por tanda

`fms1_cvbs_offline <tanda> --mode s8 --std pal --stream 1` (120 ms = 1.875 líneas / 6 campos):

| Tanda | Campos completos | `vsync` | `hsync` aceptados | Líneas/campo | Dibujadas | Con color | Fin |
|---|---:|---:|---:|---|---:|---:|---|
| t1 | 5 | 6/6 | 1.847 | 313, 312, 313, 312 | 1.620 | **1.605 (99,1 %)** | enganchado, 0 perdidas |
| t2 | 6 | 6/6 | 1.848 | 312, 313, 312, 313, 312 | 1.708 | **1.697 (99,4 %)** | enganchado, 0 perdidas |
| t3 | 6 | 6/6 | 1.847 | 313, 312, 313, 312, 313 | 1.706 | **1.697 (99,5 %)** | enganchado, 0 perdidas |

- ✅ **Sincronismo:** 6/6 verticales, alternancia 312/313 (entrelazado), ~309–310 flancos H por campo
  más las líneas del intervalo vertical que cubre el volante, 288/288 líneas activas por campo. Las
  1–2 líneas por campo sin color son las del borde del campo sin burst (supresión de burst PAL).
- ✅ **Adquisición en frío:** el primer vertical llega a los 7–28 ms (según la fase de la captura) y
  el primer campo completo y limpio es el siguiente. En `auto` + modo continuo el primer campo PAL
  con color es el 3.º (termina a los 47–68 ms), porque el 1.º y el 2.º se decodifican aún con geometría NTSC.
- ✅ **Imagen contra la referencia del otro frente** (campo nuestro frente al mismo campo de
  `build/usbrx/img/t*_frame_color.png`, `build/cvbsval/compare.py`):

| Tanda | Desalineado | Luma NCC | Luma PSNR | Tono | Correlación de croma | Saturación / ref |
|---|---|---:|---:|---:|---:|---:|
| t1 | +1 px, 0 líneas | 0,993 | 30,5 dB | +0,1° | 0,968 | 0,86 |
| t2 | +1 px, 0–1 líneas | 0,992 | 31,3 dB | +1,1° | 0,987 | 0,84–0,85 |
| t3 | +1 px, 1 línea | 0,976 | 29,6 dB | +0,7° | 0,979 | 0,81 |

  Revisadas a ojo (`build/cvbsval/t{1,2,3}_fix_field0*_blit640x360.png`): t1 monitor y segunda
  pantalla con el bosque azul/amarillo; t2 una mano con tono de piel; t3 la cámara tapada (rojos) con
  borde verde; OSD legible en las tres (`DISARMED`, `CRASH FLIP SWITCH`, `10MW`, `R:7:400`, `AOS 5R`,
  voltajes). Coinciden con la descripción de `V2_USB_RX_CVBS.md` Paso 3.
- 🟡 Diferencias menores no corregidas: la imagen sale 1 px a la derecha de la referencia; un campo
  queda una línea desplazado respecto al otro (el contador arranca en el vertical, que cae media
  línea distinto en cada campo; irrelevante mostrando campos sueltos a 640×288→360); ganancia de luma
  0,90 (blanco = 2,5×sync, relación de NTSC; en PAL es 7/3) y saturación 0,81–0,86.
- ✅ **Robustez medida** (t1): mismo resultado con trozos de 64, 983, 4.096, 15.360 y 65.536 muestras;
  y con la señal ÷2,4…÷24 (sync de 1,24 a 0,125 rad) engancha igual y la imagen no cambia (PSNR
  30,5 → 30,3 dB a ÷12): ni la cuantización a `int8` ni la escala limitan.

## Paso 6 — Coste de CPU

Host x86-64 de sobremesa (Intel Core i7 de 14.ª generación), un hilo, gcc 16.2 `-O2` (igual con `-O3`),
`--reps 30` sobre el flujo completo en trozos de 1 ms, mínimo / media:

| Tanda | Con color: ns/muestra | **ms por campo PAL** (307.200 muestras) | Solo luma: ns/muestra | ms por campo |
|---|---:|---:|---:|---:|
| t1 | 8,59 / 8,72 | **2,64 / 2,68** | 5,87 / 5,94 | 1,80 / 1,83 |
| t2 | 8,86 / 8,95 | **2,72 / 2,75** | 5,94 / 6,00 | 1,82 / 1,84 |
| t3 | 8,88 / 8,99 | **2,73 / 2,76** | 5,93 / 6,03 | 1,82 / 1,85 |

- ✅ Medido campo a campo en la pasada con volcado: 2,79–2,82 ms por campo (media de 4–5 campos).
  **13–14 % de un núcleo x86 a 50 campos/s; 7,4× tiempo real.** Antes del arreglo la etapa costaba
  6,0 ns/muestra (1,85 ms/campo) porque no decodificaba color; el color añade ~2,8 ns/muestra.
- ✅ **Coincide con `ANALOG_RAW_A53.md` §3**, que da 9,2 ns/muestra (~2,4 ms por campo NTSC de 256 k
  muestras) para `fm_cvbs_process_fm_s8` con señal sintética: con señal real sale 8,6–8,9 ns/muestra.
  El campo PAL cuesta más en ms (2,7) solo porque tiene un 20 % más de muestras, y dispone de 20 ms
  en vez de 16,7: la fracción de núcleo es la misma.
- 🟡 **Estimación A53 (3–5× x86, sin medir en gafas):** **7,9–13,8 ms por campo PAL con color = 0,4–0,7
  núcleos** a 50 campos/s (5,4–9,2 ms solo luma). Esto es solo la mitad CVBS. En la vía A hay que sumar
  el discriminador (~4 ns/muestra en x86 según §3 → 1,2 ms por campo PAL, 3,7–6,1 ms en A53): total
  **~11,6–19,9 ms por campo frente a 20 ms disponibles (0,6–1,0 núcleos)**, la misma conclusión de §3 y
  §4 («cabe, pero justo»). `dsp_us_per_field` en gafas sigue siendo la medida pendiente.

## Veredicto

- ✅ **El decodificador sirve para la señal real por la entrada que usa nuestra cadena**
  (`fm_cvbs_process_fm_s8`, modo continuo): engancha sincronismo H y V en las 3 tandas, reconstruye
  una imagen igual a la de referencia y, **con el arreglo de este frente**, decodifica color PAL
  correcto en el 99 % de las líneas. Coste de la mitad CVBS: 2,7 ms por campo en x86.
- ❌ **Sin el arreglo, el color PAL no funcionaba con señal real** (ni con la sintética: salía con V
  invertido y nadie lo comprobaba). La luma y el sincronismo sí funcionaban.
- ❌ **`fm_cvbs_process_i16` no es la entrada para `FMS1`**: espera I/Q y discrimina. Para consumir
  banda base real hay que ir por `fm_cvbs_process_fm_s8` (o añadir una entrada `int16` real, no
  hecha: no la necesita nuestra cadena, que entrega FM-S8).
- ✅ Configuración validada: `fm_cvbs_init(d, 15360000, 1)` + `fm_cvbs_enable_stream_mode(d)` +
  `fm_cvbs_set_std(d, PAL o AUTO)`.

## Límites de esta validación

- Solo **PAL, canal R7, una sesión**, 3 × 120 ms (6 campos por tanda): no hay captura NTSC real, ni
  señal débil, ni tramos largos. La ruta NTSC no se tocó y solo está validada con señal sintética.
- El banco valida la **mitad CVBS**. El discriminador FM de nuestra cadena (I/Q → FM-S8) no interviene:
  `FMS1` llega ya demodulado por el dispositivo del tercero, con su escala y su filtrado.
- Coste en A53 estimado, no medido. Nada de esto se ha ejecutado en las gafas.

## Pendiente

- 🟡 Medir `dsp_us_per_field` en gafas con el decodificador corregido (prueba de `ANALOG_RAW_A53.md`).
- 🟡 Captura NTSC real y captura con señal débil para repetir este banco (el driver no cambia).
- 🟡 `s2_sdr_daemon.c:1025` (camino legado) y `mods/analog-video/analog_video.c:1111` no activan el
  modo continuo: con norma forzada y flujo continuo pueden no adquirir línea (Paso 2). No tocados.
- 🟡 Ajustes finos no hechos: +1 px horizontal, blanco PAL (7/3×sync), saturación 0,81–0,86, y la
  línea de desfase entre campos si algún día se entrelazan los dos campos en un cuadro.
- 🟡 `docs/INDEX.md` y `framework/sdr/README.md` no enlazan aún esta bitácora ni el driver (los
  integra el coordinador).

## Commits

| Hash | Asunto |
|---|---|
| `688ec0c` | tools(sdr): driver offline FMS1 -> fm_cvbs_demod y bitacora de validacion con senal real |
| `281bf14` | fix(sdr): color PAL de fm_cvbs_demod con senal real (signo de V, conmutacion, color killer) |
| `cc0e257` | docs(v2-cvbs-validacion): diagnostico del color PAL, arreglo, resultados por tanda, CPU y veredicto |

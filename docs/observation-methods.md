# Métodos de observación replicables (para TinkerGlass)

> **Fuente:** visualRea / FelipeCris. Se aporta con atribución bajo la política de contribución
> del repo destino (TinkerGlass, AGPL-3.0).
>
> **Objetivo de este documento:** que cada observación que citamos ("se observó X") sea
> **reproducible** por cualquiera con unas G3 (`e3t_zv902`, build `1400`/`1600`) y nuestras
> herramientas, **sin** depender de ningún binario, volcado ni byte del framework de terceros de
> pago. El lector corre el procedimiento en **su propio dispositivo** y regenera la observación.
>
> **Línea clean-room (importante):** lo que se publica aquí es el **método** (cómo mirar) y
> **nuestras herramientas genéricas** (cómo capturar/medir). Lo que se observa es una **interfaz de
> hardware/dispositivo** (un formato de muestras en un endpoint USB, un buffer en memoria, una
> cabecera de imagen) sobre un equipo que el lector posee. **No** se republica ni se deriva código
> del binario del framework de terceros. Donde una observación concreta rozaba ese binario, se dice
> explícitamente y se marca 🟡 para que el mantenedor decida.

Convención: ✅ confirmado con evidencia reproducible · 🟡 parcial / revisar procedencia · ❌ descartado.

---

## M1 · Identificar el perfil de firmware cargado sin descifrar (issue #99)  ✅

**Pregunta que responde:** ¿qué perfil (`za530_pro`, `wa140`, …) está cargado, y cuál es su
`omc_init` esperado? Es la base del fix fail-closed de #99.

**Necesitas:** un volcado de las 5 imágenes del módem (`ap.img`, `dsp.img`, `l1c.img`, `cp.img`,
`rxdfe.img`) de **tus** G3 — las obtienes por tu propio camino de bringup/volcado, no las aporta
nadie. Python 3.

**Herramienta nuestra:** [`scripts/sparrow2_imh_inspect.py`](../scripts/sparrow2_imh_inspect.py)
(100 % nuestra, sin firmware embebido; trae `--selftest`).

**Procedimiento:**
```sh
# Autoprueba sin firmware (valida el parser):
python sparrow2_imh_inspect.py --selftest

# Inspeccionar una imagen tuya:
python sparrow2_imh_inspect.py ap.img
#   → tipo IM*H/SDRH, versión, fecha BCD, direcciones de carga,
#     cksum_plain, tabla de secciones, perfil de entropía, omc_init.

# Fingerprint de las 5 imágenes a la vez:
python sparrow2_imh_inspect.py ap.img dsp.img l1c.img cp.img rxdfe.img --json
```

**Qué observas (reproducible):** la cabecera `IM*H`/`SDRH` no está cifrada; `cksum_plain` y las
direcciones de carga salen en claro. Cruzando `cksum_plain` + `sha256` contra la tabla de
fingerprints (ver `issue-99-profile-map.md`) identificas el perfil **sin** la clave TBIE. El
`omc_init` por perfil (p. ej. `za530_pro = 0xa625`) es el valor que tu preflight compara.

**Clean-room:** la cabecera `IM*H` es un formato de contenedor de DJI observado sobre tus propias
imágenes; el parser es nuestro. No hay nada del framework de terceros.

---

## M2 · Capturar la salida continua del módem por USB sin pérdidas  ✅

**Pregunta que responde:** ¿cómo subo al AP (Linux) el flujo continuo de muestras del módem sin
perder bytes, para luego demodular?

**Herramienta nuestra:** [`framework/sdr/s2_usb_stream.{c,h}`](../framework/sdr/s2_usb_stream.c)
+ [`s2_ring.h`](../framework/sdr/s2_ring.h) (lector usbfs asíncrono `SUBMITURB`/`REAPURB` +
anillo SPSC sin pérdidas silenciosas; `test_s2_usb_stream.c` lo prueba en host). Genérico: no sabe
nada del contenido, solo mueve bytes de un endpoint a un anillo.

**Procedimiento (host de prueba):**
```sh
cc -O2 -o test_s2_usb_stream framework/sdr/test_s2_usb_stream.c framework/sdr/s2_usb_stream.c
./test_s2_usb_stream        # verifica el transporte y el anillo a GB/s
```
En dispositivo, apuntas el lector al endpoint del módem y vuelcas el anillo a un fichero/consumidor.

**Clean-room:** transporte genérico sobre usbfs; aplicable a cualquier endpoint. Nada del tercero.

---

## M3 · Observar el formato de muestras del módem (lo que llamamos "FM-S8")  🟡

**Pregunta que responde:** ¿qué forma tienen las muestras que emite el módem por el endpoint de
captura?

**Método replicable:** con M2 capturas crudo el endpoint en **tus** G3 y analizas el buffer
(tamaño de muestra, signo, cadencia, cabecera de trama). Nuestro parser/discriminador
(`s2_fm_s8.h` + discriminador asociado — **no incluido en este repo todavía**, pendiente de
revisión de procedencia; disponible bajo petición) consume ese formato: registro `FMS8`,
1 byte/muestra, discriminador incremental. El **discriminador y el parser son nuestros**; el
**layout de trama lo modelamos observando el tráfico**.

**Por qué 🟡:** el layout de trama se caracterizó observando el framework de terceros en
funcionamiento. Publicar *el método de sniff* (M2 sobre tu propio equipo) y *nuestro parser* es
clean-room; publicar el layout como "esto es lo que hace su binario" roza su RE. **Recomendación:**
aportar M2 + nuestro parser y dejar que el mantenedor **regenere el layout** desde su propia captura;
documentar el formato como "interfaz observada en el dispositivo", no como RE del binario del tercero.
Decisión final de procedencia: mantenedor / Felipe.

---

## M4 · Observar el tap IQ del RXDFE (diversidad / MRC)  🟡

**Pregunta que responde:** ¿dónde está el IQ vivo para combinar antenas (MRC)?

**Observación (nuestra RE del hardware):** buffer IQ en `0x73200000` = **2 cadenas complejas**
intercaladas `[A_I, A_Q, B_I, B_Q]`, rango ±1448, combinables por MRC. Es el observable natural de la
combinación de diversidad.

**Método replicable:** con el AP en RAM leyendo esa ventana física en **tus** G3, vuelcas el buffer y
confirmas las 2 cadenas (patrón intercalado, rango). Nuestro MRC
(`s2_mrc.{c,h}` — **no incluido en este repo todavía**, pendiente de separar nuestros añadidos del
linaje OpenDJI/MIT y confirmar licencia; disponible bajo petición) combina esas cadenas.

**Por qué 🟡:** la dirección y el layout provienen de nuestra RE del camino RX del dispositivo; el
MRC tiene **linaje OpenDJI (MIT)** + añadidos nuestros para G3. TinkerGlass ya tiene linaje OpenDJI
(`view/LICENSE.OpenDJI`), así que debería ser compatible; **separar lo nuestro de lo upstream y
confirmar licencia** antes de ✅.

---

## M5 · Medir FM→CVBS de forma reproducible (issue #170)  ✅

**Pregunta que responde:** ¿cómo convierto "se demodula" en un *measurement log* con números y un
*PAL test plan*?

**Herramientas nuestras:** [`framework/sdr/fm_cvbs_demod.{c,h}`](../framework/sdr/fm_cvbs_demod.c)
(demod CVBS: sincronismo H/V, luma, croma PAL/NTSC con fix de signo de V / conmutación de línea /
color-killer; + discriminador FM), discriminador `atan2` por LUT entera
([`s2_fm_atan2_lut6.h`](../framework/sdr/s2_fm_atan2_lut6.h) + `gen_fm_lut6.py`), y el arnés de
**señal sintética** (`test_fm_cvbs.c`, `test_fm_synth.h`, `fms1_cvbs_offline.c`) con métricas
PSNR / NCC / hsync / color. **Todo nuestro; los vectores son sintéticos.**

**Procedimiento:**
```sh
cc -O2 -o test_fm_cvbs framework/sdr/test_fm_cvbs.c framework/sdr/fm_cvbs_demod.c
./test_fm_cvbs        # genera vectores NTSC/PAL sintéticos y reporta PSNR/NCC/hsync/croma
```

**Qué observas (reproducible):** el discriminador por LUT es exacto a ±1 LSB (≈96 % de muestras
idénticas a la referencia en coma flotante); el demod reconstruye hsync/vsync y croma sobre los
vectores sintéticos. El detalle de método, vectores y plan A/B/C está en
[`issue-170-fm-cvbs-measurement.md`](issue-170-fm-cvbs-measurement.md).

**Pendiente con señal real 🟡:** validar con capturas CVBS reales queda fuera de clean-room si las
capturas vienen de un dispositivo de terceros; el mantenedor puede cerrar el lazo con **su** señal.

---

## Resumen de qué es directamente publicable vs. qué revisar

- **✅ publicable y replicable tal cual:** M1 (perfil/#99), M2 (transporte USB), M5 (medición
  FM→CVBS/#170). Son nuestras herramientas + método; el lector reproduce en su G3.
- **🟡 publicar como *método + herramienta nuestra*, regenerando la observación en el equipo del
  lector:** M3 (formato de muestras) y M4 (tap IQ/MRC). Se aporta el *cómo mirar* y *nuestro
  parser/MRC*; el *layout/dirección* los confirma el mantenedor desde su propia captura. Confirmar
  procedencia/licencia (OpenDJI MIT en el MRC) antes de marcarlos ✅.
- **⛔ no se publica:** ningún byte/volcado del firmware del tercero ni código derivado de su binario.
  No hace falta para replicar: el método lo regenera en el dispositivo del lector.

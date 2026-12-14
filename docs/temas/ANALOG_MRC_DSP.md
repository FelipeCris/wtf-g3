# DSP para vídeo analógico en G3

## 1. Contrato y pruebas de MRC

- ✅ Confirmado. `framework/sdr/s2_mrc.h` define hasta cuatro cadenas de IQ
  intercalado y un búfer de salida medido en muestras complejas. Se parte de
  `9463ccd` en `feature/analog-dsp-sol`.
- 🟡 Decisión. Los bloques deben estar alineados por muestra y mantener una fase
  relativa aproximadamente constante. La cadena de mayor RSSI fija la referencia.
  Con un piso de ruido equivalente, la diferencia de RSSI aproxima la diferencia
  de SNR en dB. Se aplicará una escala común si la rotación supera el rango de
  `int16_t`.
- ✅ Confirmado. `framework/sdr/test_s2_mrc.c` usa una señal coherente y ruido
  pseudoaleatorio reproducible para medir la ganancia frente a la mejor cadena.
  También cubre co-fase, pesos, rango de salida y entradas degeneradas.
- ✅ Confirmado (RED). Clang + LLD para Windows x64 compilaron la fuente C11 de
  prueba. El enlace terminó con `undefined symbol: s2_mrc_combine` (código 1).
- ❌ GCC en la primera ejecución aislada devolvió código 1 sin diagnóstico de
  `cc1`. La prueba RED y la ejecución posterior usaron Clang + LLD.
- ✅ Confirmado (GREEN). `framework/sdr/s2_mrc.c` estima la rotación mediante
  `Σ(ref · conj(iq))`, convierte las diferencias de RSSI a pesos con `10^(ΔdB/10)`
  y atenúa todo el bloque si algún componente supera el rango. Los pares de
  correlación nula quedan fuera de la suma y del cálculo de ganancia teórica.
- ✅ Confirmado en Windows x64 con `-std=c11 -O2 -Wall -Wextra -Werror -pedantic`.

  ```text
  4 chains: measured 6.011 dB, theoretical 6.021 dB (best chain -1.918 dB SNR)
  2 chains: measured 2.995 dB, theoretical 3.010 dB (best chain -1.918 dB SNR)
  test_s2_mrc: 35 checks, 0 failures (PASS)
  ```

## 2. Detección de NTSC y PAL

- ✅ Confirmado. `framework/mods/mods/analog-video/analog_video.c:817` deja
  pendiente aplicar el cambio de altura. `framework/sdr/fm_cvbs_demod.h` fija
  640 píxeles de ancho y documenta 525i/59,94 Hz y 625i/50 Hz.
- 🟡 Decisión. Una observación por campo admite ±4 líneas y ±2 Hz. Dos votos
  opuestos producen `UNKNOWN`. Tres votos consecutivos adquieren el modo y
  cinco del modo alternativo lo cambian. Si se pierde la evidencia se conserva
  el último timing confirmado y se borra la secuencia pendiente.
- ✅ Confirmado (RED). Clang + LLD compilaron `framework/sdr/test_s2_vid_mode.c`
  contra el nuevo contrato. El enlace terminó con
  `undefined symbol: s2_vid_mode_update` (código 1).
- ✅ Confirmado (GREEN). `framework/sdr/s2_vid_mode.c` entrega 640×240 a
  60000/1001 Hz de campo (NTSC) y 640×288 a 50 Hz (PAL). En Windows x64,
  `test_s2_vid_mode: 40 checks, 0 failures (PASS)`. La prueba ejercita arranque
  sin señal, detección por cada métrica, ambos sentidos de transición y 160
  observaciones consecutivas con ráfagas de ruido sin cambio de modo.

## 3. Verificación final

- ✅ Confirmado. `bash -n framework/sdr/build.sh` pasó. Ejecutados los dos
  bloques nuevos del script desde Git Bash con GCC 16.2 (Windows x64).

  ```text
  test_s2_mrc: 35 checks, 0 failures (PASS)
  test_s2_vid_mode: 40 checks, 0 failures (PASS)
  ```

  Desde `framework/sdr`, los comandos equivalentes son

  ```bash
  gcc -std=c11 -O2 -Wall -Wextra -Werror s2_mrc.c test_s2_mrc.c -lm -o /tmp/test_s2_mrc
  /tmp/test_s2_mrc
  gcc -std=c11 -O2 -Wall -Wextra -Werror s2_vid_mode.c test_s2_vid_mode.c -o /tmp/test_s2_vid_mode
  /tmp/test_s2_vid_mode
  ```

- ✅ Confirmado. Los mismos resultados con GCC `--coverage -O0 -pedantic
  -Wconversion -Wshadow -Wstrict-prototypes`. `gcov -b` registró 100 % de las
  líneas ejecutadas en ambas implementaciones. Ramas tomadas al menos una vez,
  98,28 % en MRC y 97,22 % en vídeo.
- ✅ Confirmado. Pruebas de regresión en host (Clang 14 + LLD), todas con cero
  fallos. `test_s2_shareram` G3 43/43, `test_s2_shareram` N3 43/43 y
  `test_s2_diversity` 191/191.
- ✅ Confirmado. Ambos módulos se compilaron y enlazaron juntos con Clang del
  NDK r25c (`--target=aarch64-linux-android28 -fPIC -shared -Wl,--no-undefined
  -lm`). `llvm-readelf -h -d` confirmó un ELF64 compartido para AArch64. El
  módulo MRC usa las funciones matemáticas estándar de `libm`.
- ✅ Confirmado. El diff contiene solo los archivos DSP asignados y esta
  bitácora. `git diff --check` pasó y el hook de tamaño validó los commits.
- 🟡 Pendiente de integración. Evaluar el enlace en el consumidor freestanding
  y comprobar en G3 la alineación de IQ, la relación RSSI/SNR y la tolerancia de
  detección con señales reales. La compilación cruzada verificada corresponde
  a una biblioteca Android. La compilación integral del firmware Cortex-M7
  queda fuera de los dos targets de host ejecutados.

## Commits

- `9463ccd` — `feat(sdr): contrato de interfaz MRC (s2_mrc.h) para combinacion multi-cadena` (base).
- `6a87274` — `test(sdr): cubrir combinacion IQ y validar RED de MRC`.
- `3399551` — `feat(sdr): combinar IQ por fase y peso RSSI`.
- `e3b2107` — `test(sdr): fijar el contrato NTSC/PAL y validar RED`.
- `d0b6f30` — `feat(sdr): detectar NTSC y PAL con histeresis`.
- `06f1966` — `build(sdr): ejecutar las pruebas DSP de host`.

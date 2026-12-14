# Bitácora: `s2_mrc` freestanding (sin `<math.h>`/libm) y enlace del daemon SDR

- **Rama:** `feature/daemon-libm-neon` (base `732eba0`)
- **Fecha:** 2026-12-09
- **Alcance:** `framework/sdr/s2_mrc_math.h` (nuevo), `framework/sdr/s2_mrc.c`, `framework/sdr/build.sh` (solo enlace del daemon), esta bitácora. N3 intacto (`use_mrc` gated por `g_is_g3 == 1`; sin cambios en `s2_sdr_daemon.c`, `analog_video.c` ni `s2_ap_hook.c`).

---

## 1. Diagnóstico inicial (baseline)

- ✅ **Confirmado:** Al compilar el daemon freestanding:
  ```text
  clang --target=aarch64-linux-gnu -mcpu=cortex-a53 -O2 -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -o s2d_baseline framework/sdr/s2_sdr_daemon.c framework/sdr/s2_mrc.c framework/sdr/s2_usb_bulk.c framework/sdr/fm_cvbs_demod.c
  ```
  fallaba en `framework/sdr/s2_mrc.c:5:10`:
  ```text
  framework/sdr/s2_mrc.c:5:10: fatal error: 'math.h' file not found
  ```
- ✅ **Confirmado:** Dependencias externas encontradas en `framework/sdr/s2_mrc.c`:
  - `#include <math.h>`: `hypot`, `isfinite`, `pow(10.0, db_delta / 10.0)`, `fmax`, `fmin`, `lround`, `log10`. (La co-fase usa normalización vectorial `real / hypot(real, imag)`, `imag / hypot(real, imag)`; no llama `sin`/`cos`).
  - `#include <string.h>`: `memmove` en la ruta `used == 1` (passthrough con posible solapamiento in-place). Bajo `-ffreestanding -fno-builtin -nostdlib` tampoco existe `<string.h>`/`memmove`.
  - Inicialización parcial `weighted_chain_t weighted[S2_MRC_MAX_CHAINS] = { { ref, 1.0, 0.0 } };` sustituida por asignación explícita de `weighted[0]` para evitar cualquier emisión implícita de `memset`.
- ✅ **Confirmado:** En `framework/sdr/build.sh:32`, el enlace de `s2_sdr_daemon` solo pasaba `s2_sdr_daemon.c fm_cvbs_demod.c`, omitiendo `s2_mrc.c` y `s2_usb_bulk.c`.
- ✅ **Confirmado (N3 intacto):** `framework/sdr/s2_sdr_daemon.c:937` y `:1468` mantienen `mrc_gate` y `use_mrc` estrictamente bajo `g_is_g3 == 1`. No se modificó `s2_sdr_daemon.c`.

---

## 2. Solución implementada (libm/libc-free)

- ✅ **Confirmado:** Nuevo header autocontenido [`framework/sdr/s2_mrc_math.h`](../../framework/sdr/s2_mrc_math.h) (C11 puro, solo `<stdint.h>` y `<stddef.h>`, sin `<math.h>` ni `<string.h>`):
  - `s2_mrc_isfinite_f(float)`: inspección directa de bits del exponente IEEE-754 (`(bits & 0x7f800000u) != 0x7f800000u`).
  - `s2_mrc_fabs` / `s2_mrc_fmax` / `s2_mrc_fmin`: máscara de signo IEEE-754 y comparaciones directas sobre finitos.
  - `s2_mrc_lround(double)`: truncado `(long)x` + diferencia exacta `x - (double)tr` para redondeo *half-away-from-zero* sin doble redondeo.
  - `s2_mrc_ldexp(double, int)`: escalado exacto por potencias de 2 vía bits de exponente IEEE-754 (soporta subnormales).
  - `s2_mrc_sqrt(double)`: reducción de exponente `x = m * 2^(2k)` con `m in [1, 4)` (normalizando subnormales por `2^54`) + semilla lineal + 6 pasos Newton-Raphson.
  - `s2_mrc_hypot(double, double)`: normalización por `max(|x|, |y|)` + `s2_mrc_sqrt(1 + r^2)` (sin overflow/underflow).
  - `s2_mrc_pow10(double)`: reducción `10^x = 2^k * exp(t)` con `ln(2)` partido en `LN2_HI + LN2_LO` (Cody-Waite, `k * LN2_HI` exacto) + Taylor grado 12 de `exp(t)` en `[-0.347, 0.347]` + `s2_mrc_ldexp(p, k)`. Casos exactos: `x == 0 -> 1.0`, `x < -324 -> 0.0`.
  - `s2_mrc_log10(double)`: descomposición IEEE-754 `x = m * 2^e` con `m in [sqrt(0.5), sqrt(2)]`, serie impar de `atanh` en `t = (m - 1)/(m + 1)` hasta `t^19/19` (`|t| <= 0.1716`) y conversión por `log10(e)`. Caso exacto: `x == 1.0 -> 0.0`.
  - `s2_mrc_memmove_i16(int16_t *, const int16_t *, size_t)`: copia segura ante solapamiento comparando `(uintptr_t)` sin `<string.h>`.
- ✅ **Confirmado:** [`framework/sdr/s2_mrc.c`](../../framework/sdr/s2_mrc.c) migrado a `s2_mrc_math.h` sin `#include <math.h>` ni `#include <string.h>`.
- ✅ **Confirmado:** [`framework/sdr/build.sh`](../../framework/sdr/build.sh) actualizado únicamente en la línea de enlace del daemon (`s2_sdr_daemon.c s2_mrc.c s2_usb_bulk.c fm_cvbs_demod.c`, LF preservado).

---

## 3. Precisión frente a `libm` (medida en host, gcc 16.2.0 UCRT64)

| Función | Dominio evaluado | Error máximo vs `libm` | Notas |
|---|---|---|---|
| `s2_mrc_sqrt` | `[1e-300, 1e300]` + 52 subnormales | `2.220e-16` (rel) | ~1 ULP |
| `s2_mrc_hypot` | magnitudes `[1e-50, 1e50]`, 2000 ángulos | `4.240e-16` (rel) | ~2 ULP |
| `s2_mrc_pow10` | rango MRC `x in [-10, 0]` (`ΔRSSI in [-100, 0] dB`) | `4.025e-15` (rel) | `pow10(0)=1`, `pow10(-FLT_MAX/10)=0` |
| `s2_mrc_pow10` | rango amplio `x in [-300, 0]` (300k puntos) | `1.218e-13` (rel) | `pow10(-325)=0` |
| `s2_mrc_log10` | rango MRC `weight_sum in [1, 4]` (100k puntos) | `1.110e-16` (abs) | `10*log10`: `1.110e-15 dB` (tol test: `1e-3 dB`) |
| `s2_mrc_log10` | rango amplio `[1e-300, 1e300]` | `1.137e-13` (abs) | `log10(1.0) == 0.0` exacto |
| `s2_mrc_lround` | `[-32768, 32767]` × 6 puntos (393,216 casos) | `0` discrepancias | incluye `±0.5` y `±0.5 ∓ 1 ULP` |
| `s2_mrc_isfinite_f` | `±0`, `±FLT_MAX`, `FLT_MIN`, `±Inf`, `NaN` | `0` discrepancias | PASS |

---

## 4. Verificación de builds y tests

### 4.1 Link freestanding del daemon (`-O2` y `-O3`)
- ✅ **Confirmado (`-O2`, comando de verificación):**
  ```text
  clang --target=aarch64-linux-gnu -mcpu=cortex-a53 -O2 -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -o s2d_verify framework/sdr/s2_sdr_daemon.c framework/sdr/s2_mrc.c framework/sdr/s2_usb_bulk.c framework/sdr/fm_cvbs_demod.c
  ```
  - Resultado: **exit 0**, `87,760 B`, ELF64 AArch64 EXEC estático, `_start` en `0x21eed0`, `s2_mrc_combine` enlazado en `0x21f310` (`T`), **`llvm-nm -u`: 0 símbolos indefinidos**.
- ✅ **Confirmado (`-O3`, flags exactos de `build.sh`):**
  ```text
  clang --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -Wall -Wextra -fno-stack-protector -ffreestanding -fno-builtin -nostdlib -static -Wl,--build-id=none -Wl,-z,noseparate-code -Wl,-z,max-page-size=4096 -o s2_sdr_daemon_O3 framework/sdr/s2_sdr_daemon.c framework/sdr/s2_mrc.c framework/sdr/s2_usb_bulk.c framework/sdr/fm_cvbs_demod.c
  ```
  - Resultado: **exit 0**, `132,640 B`, **0 warnings**, **`llvm-nm -u`: 0 símbolos indefinidos**.
- ✅ **Confirmado (objetos `s2_mrc.o` aislados):** `llvm-nm -u s2_mrc_aarch64.o` y `nm -u s2_mrc_host.o` → **0 símbolos indefinidos** en ambos.

### 4.2 Host test `test_s2_mrc` (sin `-lm` y sin relajar tolerancias)
- ✅ **Confirmado:**
  ```text
  gcc -std=c11 -O2 -Wall -Wextra -Werror framework/sdr/s2_mrc.c framework/sdr/test_s2_mrc.c -o t_verify.exe && ./t_verify.exe
  ```
  Salida:
  ```text
  4 chains: measured 6.011 dB, theoretical 6.021 dB (best chain -1.918 dB SNR)
  2 chains: measured 2.995 dB, theoretical 3.010 dB (best chain -1.918 dB SNR)
  test_s2_mrc: 35 checks, 0 failures (PASS)
  ```
  (Nota de entorno Windows: anteponer `C:\msys64\ucrt64\bin` a `PATH` evita colisión de DLLs entre NDK y `cc1.exe`).
- ✅ **Confirmado (regresión N3/G3):** `test_s2_diversity.c` → **191 checks, 0 failures (PASS)**.

### 4.3 Mod bionic `analog_video.c` (NDK r25c)
- ✅ **Confirmado:**
  ```text
  C:\Android\ndk\android-ndk-r25c\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe --target=aarch64-linux-android28 -O2 -Wall -Wextra -fPIC -fvisibility=hidden -I framework/mods -shared -o m_verify.so framework/mods/mods/analog-video/analog_video.c
  ```
  - Resultado: **exit 0**, `73,104 B`, 0 warnings.

---

## Commits

- `210e80e` — `docs(sdr): abrir bitacora DAEMON_LIBM_NEON con diagnostico baseline`
- `cfec625` — `fix(sdr): eliminar dependencia de <math.h>/<string.h> en s2_mrc`
- `c34d73d` — `build(sdr): enlazar s2_mrc.c y s2_usb_bulk.c en s2_sdr_daemon freestanding`
- *(siguiente commit)* — `docs(sdr): registrar verificacion, precision y cierre en DAEMON_LIBM_NEON`

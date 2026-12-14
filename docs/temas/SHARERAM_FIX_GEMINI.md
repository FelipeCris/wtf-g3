# Bitácora: Corrección de colisión SHARERAM I/Q en Goggles 3 (`0x731d8000` → `0x73278000`)

> **Fecha:** 2026-12-09 · **Rama:** `experiment/sharemem-fix-gemini` (worktree aislado)  
> **Alcance hardware:** **DJI Goggles 3 (`e3t_zv902`, fw `01.00.1400`/`01.00.1600`)**. Las rutas de **Goggles N3 (`e3t_zv300`, `01.00.0900`)** permanecen **idénticas al upstream** (demostrado por test host y desensamblado Cortex-M7).  
> **Restricciones:** 0 acciones contra hardware físico · sin secretos/seriales/boot_id/claves/rutas de usuario · sin push (a cargo del coordinador).  
> **Convención:** `✅ Confirmado` (con evidencia `ruta:línea`) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.

---

## 1. Procedencia del hallazgo vs nuestra RE propia

Para mantener trazabilidad limpia en repositorio público:

| Concepto | Origen / Procedencia | Certeza y evidencia |
|---|---|---|
| Colisión en G3 de `0x731d8000..0x73277fff` (`0x731d8000..0x731effff` RAM viva L1C; `0x73200000..0x73277fff` buffer stock RXDFE; `0x733c0000+` DMA Ch0) y ventana libre **`0x73278000`**, máx **`0x140000`** (`1,280 KiB`) | **Idea/constantes adoptadas de RE externa:** fork **AnalG3N** (licencia MIT, autor `0x796935`, `https://codeberg.org/yi5/AnalG3N`, `sdr/s2_ap_hook.c:68-71`), documentado en [`docs/temas/ANALG3N_ANALISIS_GEMINI.md`](ANALG3N_ANALISIS_GEMINI.md#L106) y [`ANALG3N_ANALISIS_GEMINI.md:171-172`](ANALG3N_ANALISIS_GEMINI.md#L171-L172). **No se copió código externo**; la corrección y los helpers están escritos en nuestro propio código. | `✅ Confirmado` como referencia externa documentada; `🟡` verificación física en nuestra G3 pendiente de prueba en hardware por Felipe. |
| Región MPU `R12` en AP Cortex-M7 cubre `0x73000000..0x733fffff` (4 MiB SHARERAM RW, XN) | **Nuestra RE propia** (base vendorizada `LAP87/OpenDJI @ c140dbf`): `framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:27` y `framework/sdr/s2_ap_hook.c:135-141`. | `✅ Confirmado` — `0x73278000..0x733b7fff` (`0x73278000 + 0x140000 = 0x733b8000`) queda **100 % dentro de `R12`** y deja `32 KiB` de guarda antes de DMA Ch0 (`0x733c0000`). |
| Motor DMA Ch1 (`0x50020000`) acepta dirección destino programable `+0x2c` y longitud `+0x28` | **Nuestra RE propia:** `framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:39`. `0x731d8000` se heredó de N3 (`0x731d8000 + 0x1e8000 = 0x733c0000`), no por requisito hardware de G3. `0x73278000` mantiene alineación de `32 KiB` y `0x140000` es múltiplo exacto de `64 KiB`, `64 B`, `8 B` y `4 B`. | `✅ Confirmado` — **sin conflicto con nuestra RE**. |
| Por qué G3 ocupa más SHARERAM baja que N3 | **Nuestra RE propia:** `framework/vendor/opendji/findings/sdr/sparrow2-architecture.md:7,75-76` confirma que `pwr.bin` (`0x73000000`), `l1c_seg1` (`0x73018000`), `cp_seg1` (`0x73078000`) y `shminfo` (`0x731b6850`) viven en SHARERAM, y que G3 (`1400`/`1600`) usa imágenes de firmware Sparrow2 más grandes (`l1c.img` `644,736 B`, `cp.img` `509,312 B`, `ap.img` `317,344 B`) que N3 (`0900`). | `✅ Confirmado` — explica el desplazamiento del inicio libre de `0x731d8000` (N3) a `0x73278000` (G3). |

### Trade-off documentado por reducción de ventana en G3 (`0x1e8000` → `0x140000`)

- `✅ Confirmado` — A `bw=4` (`15.36 MSPS`, 1 antena, `8 B/muestra`):
  - En N3 (`0x001e0000` B = `1,966,080` B): `245,760` pares = `16.00 ms` (~252 líneas NTSC).
  - En G3 (`0x00140000` B = `1,310,720` B): `163,840` pares = `10.67 ms` (~168 líneas NTSC / ~167 líneas PAL).
- `✅ Confirmado` — Verificado en host con `framework/mods/mods/analog-video/test_host.c`: `fm_cvbs_demod.c` es stateful y engancha sin problemas en `10.67 ms` (`>= 140` pulsos H-sync por captura, muy por encima del umbral `h_gain >= 20`, produciendo contraste real de barras en el plano NV12 del mock VOP).

---

## 2. Auditoría completa y cambios aplicados en `framework/`

| Archivo y líneas (pre-cambio) | Qué contenía | Cambio aplicado (código nuestro) |
|---|---|---|
| *(nuevo)* `framework/sdr/s2_shareram.h` | — | Cabecera freestanding (0 `#include`s, compatible con `-nostdinc` y Cortex-M7) que centraliza `S2_IQ_DUMP_DST`, `S2_IQ_DUMP_MAX`, `S2_IQ_CAPTURE_BYTES`, `S2_IQ_RING_I8_LEN`, `S2_IQ_RING_RAW_LEN` (variantes `_G3` y `_N3` + selección por `#ifdef TARGET_G3_1400`), guardas `#error` en compilación contra solape con DMA Ch0 (`0x733c0000`) y helpers puros `s2_buildprop_is_g3()` / `s2_calc_wrap_off()`. |
| `framework/sdr/s2_ap_hook.c:64-65` | `IQ_DUMP_DST = 0x731d8000u`, `IQ_DUMP_MAX = 0x001e8000u` sin separar N3 vs `TARGET_G3_1400`. | Migrado a `S2_IQ_DUMP_DST` / `S2_IQ_DUMP_MAX` vía `s2_shareram.h`: G3 = `0x73278000u` / `0x00140000u`; N3 intacto (`0x731d8000u` / `0x001e8000u`). |
| `framework/sdr/s2_ap_hook.c:294,409` | **Overflows latentes detectados al mover G3 a `0x73278000`:** `run_iq_stream_i8` tenía `ring_len = 0x001e0000u` (`0x73278000 + 0x1e0000 = 0x73458000 > 0x73400000` MPU `R12` → HardFault) y `run_iq_stream_raw` tenía `ring_len = 0x00180000u` (`0x73278000 + 0x180000 = 0x733f8000 > 0x733c0000` → pisaba DMA Ch0). | Migrados a `S2_IQ_RING_I8_LEN` y `S2_IQ_RING_RAW_LEN` (`0x00140000u` en G3, múltiplo exacto `20 × 64 KiB`; `0x001e0000u` / `0x00180000u` intactos en N3). |
| `framework/sdr/s2_sdr_daemon.c:501,809,1232,1420` | `ANALOG_IQ_BYTES = 0x001e0000u` y `calc_wrap_off` con `base_dst = 0x731d8000u` fijo. | Incluye `s2_shareram.h`; `init_target_iq_window()` lee `/system/build.prop` en runtime (`e3t_zv902` → `0x73278000u` / `0x00140000u`; `e3t_zv300` → `0x731d8000u` / `0x001e0000u`, ruta N3 idéntica); `calc_wrap_off()` delega en `s2_calc_wrap_off()`. |
| `framework/sdr/s2_usb3_ctl.c:657` (`bench`) | Default `src = 0x731d8000u`. | Incluye `s2_shareram.h`; `detect_default_iq_dst()` lee `/system/build.prop` (`e3t_zv902` → `0x73278000u`; `e3t_zv300` → `0x731d8000u`). (`iq` default `0x0012c000` ya cumple `<= 0x00140000`.) |
| `framework/mods/mods/analog-video/analog_video.c:113-115,410-417` | Plugin G3-only con `AV_SHARERAM_IQ_BASE = 0x731d8000u`, `AV_IQ_DUMP_MAX = 0x001e8000u`, `AV_IQ_DEFAULT_BYTES = 0x001e0000u`. | Incluye `../../../sdr/s2_shareram.h` → `S2_IQ_DUMP_DST_G3` (`0x73278000u`), `S2_IQ_DUMP_MAX_G3` (`0x00140000u`), `S2_IQ_CAPTURE_BYTES_G3` (`0x00140000u`) y `av_calc_wrap_off()` delega en `s2_calc_wrap_off()`. `test_host.c` ampliado con aserciones de no-colisión G3 y rechazo de `0x001e0000`. |
| `framework/sdr/iq_inspect.py:4` | Docstring con cita live N3 (`0x731d8000`). | Cita N3 preservada intacta; añadida nota acotada G3 (`0x73278000`, máx `0x140000`). |
| *(nuevo)* `framework/sdr/test_s2_shareram.c` + `framework/sdr/build.sh` | — | Suite host dual (`-DTARGET_G3_1400` y N3 default) que demuestra tanto la corrección G3 como la preservación bit-a-bit de N3; cableada en `framework/sdr/build.sh`. |
| `framework/sdr/s2_iq_probe.py:48-69` | Script **solo N3** (`detect_n3_transport()`, usa `s2_sdr_agent.bin` con símbolos LK N3 `01.00.0900`). | **No modificado** (regla de alcance G3: no tocar rutas N3). |
| `framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md` | Snapshot vendorizado inmutable de `LAP87/OpenDJI @ c140dbf`. | **No modificado** (referencia upstream; delta documentado aquí). |

---

## 3. Verificación (builds aarch64/Cortex-M7, tests host e higiene)

Todas las compilaciones y tests se ejecutaron offline (0 hardware físico), con artefactos temporales fuera del árbol de git:

### 3.1 Tests host (`gcc 16.2.0`, `-Wall -Wextra -Werror`)

- `✅ Confirmado` `test_s2_shareram.c` (`-DTARGET_G3_1400`): **43 checks, 0 failures (PASS)** — valida `0x73278000`, `0x00140000`, margen bajo `0x733c0000`, `s2_buildprop_is_g3`, y rechazo de direcciones colisionantes `0x731d8000..0x73277fff`.
- `✅ Confirmado` `test_s2_shareram.c` (N3 default): **43 checks, 0 failures (PASS)** — demuestra ruta N3 idéntica al upstream (`0x731d8000`, `0x001e8000`, `0x001e0000`, `0x00180000`).
- `✅ Confirmado` `framework/sdr/test_fm_cvbs.c` + `fm_cvbs_demod.c`: **ALL PASS** (`TEST1` `25.15 dB` / `325.9 fps`, `TEST2` `22.20 dB`, `TEST3` `24.15 dB` / `627.0 fps`).
- `✅ Confirmado` `framework/sdr/test_dji_vop_display.c` + `dji_vop_display.c`: **140 checks, 0 failures -> ALL PASS**.
- `✅ Confirmado` `framework/mods/mods/analog-video/test_host.c`: **137 checks, 0 failures (PASS)** — incluye test end-to-end sintético de `10.67 ms` (`0x140000` B) NTSC I/Q @ `15.36 MSPS` con wrap sobre `0x73278000` → `fm_cvbs_process_i16_strided` → `dji_vop_push_argb` NV12.
- `✅ Confirmado` Python: `py_compile framework/sdr/iq_inspect.py` OK · `s2_ap_bringup.py --selftest` **PASS (7/7)** · `s2_profile_preflight.py --selftest` **PASS**.

### 3.2 Cross-compile (NDK r25c `C:\Android\ndk\android-ndk-r25c`, `-Wall -Wextra -Werror`)

- `✅ Confirmado` **Cortex-M7 `s2_ap_hook.c` G3 (`--target=armv7em-none-eabi -mcpu=cortex-m7 -mthumb -DTARGET_G3_1400`, linkeado con `s2_ap_hook.ld`):** `s2_ap_hook_g3.bin` = `5,053 B`, entrada exacta `00051000 T wtfg3_omc_hook`, `__bss_start = 61180000`, `__bss_end = 61191004`. Desensamblado (`llvm-objdump -d`): **10 referencias `0x7327` (`0x73278000`) y 0 referencias `0x731d` (`0x731d8000`)**.
- `✅ Confirmado` **Cortex-M7 `s2_ap_hook.c` N3 (sin `-DTARGET_G3_1400`, linkeado con `s2_ap_hook.ld`):** `s2_ap_hook_n3.bin` = `5,033 B`. Desensamblado: **12 referencias `0x731d` (`0x731d8000`) y 0 referencias `0x7327`** (N3 intacto).
- `✅ Confirmado` **AArch64 freestanding `s2_usb3_ctl`** (`--target=aarch64-linux-android28 -nostdlib -nostdinc -static`): `21,776 B`, `ELF64 EXEC AArch64`, 0 warnings.
- `✅ Confirmado` **AArch64 freestanding `s2_sdr_daemon`** (`--target=aarch64-linux-android28 -ffreestanding -nostdlib -static`): `123,104 B`, `ELF64 EXEC AArch64`, 0 warnings.
- `✅ Confirmado` **AArch64 Bionic `mod_analog_video.so`** (`aarch64-linux-android28-clang -shared -fPIC -fvisibility=hidden`): multi-TU `49,816 B`, single-TU `49,984 B` (exporta únicamente `wtfg3_mod_entry`), 0 warnings.

### 3.3 Higiene y auditoría de restos

- `✅ Confirmado` `python framework/mods/tools-dev/check_repo.py tree`: `OK: repository policy (tree, max 5 MiB per file).`
- `✅ Confirmado` `git grep -niE "731d8000|1e8000" framework/`: cero usos activos en código G3; las únicas apariciones restantes son constantes N3 explícitas (`s2_shareram.h`), tests de regresión, comentarios/docstrings, `s2_iq_probe.py` (N3-only) y el snapshot vendorizado `framework/vendor/opendji/`.

### 3.4 Pendiente en hardware (a cargo de Felipe)

- `🟡` Recompilar `s2_ap_hook_g3.bin` (vía `framework/sdr/build.sh` con `arm-none-eabi-gcc` o NDK `clang + ld.lld`) y validar en la G3 física (`e3t_zv902`) que `CMD_IQ_CAPTURE` y `CMD_IQ_STREAM_RAW` operan desde `0x73278000` (máx `0x140000`) sin corrupción ni resets de L1C/RXDFE.

---

## 4. Commits

| Hash | Asunto |
|---|---|
| `cad971c` | `docs(sdr): start SHARERAM_FIX_GEMINI log with G3 collision audit` |
| `c46f81c` | `fix(sdr): move G3 SHARERAM IQ DMA window to 0x73278000 (max 0x140000)` |
| `8d8b562` | `fix(analog-video): align G3 SHARERAM IQ base/max with s2_shareram.h` |
| *(este commit)* | `docs(sdr): record build/test verification and commit log in SHARERAM_FIX_GEMINI` |

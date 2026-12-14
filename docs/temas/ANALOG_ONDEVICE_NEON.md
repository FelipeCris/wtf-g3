# Bitácora: Cableado on-device del pipeline analógico (G3 `e3t_zv902`)

> **Fecha:** 2026-12-09 · **Rama:** `feature/analog-ondevice-neon` (worktree aislado)  
> **Dispositivo objetivo:** **DJI Goggles 3 (`e3t_zv902`, fw `01.00.1400` / `01.00.1600`)**. Las rutas de **Goggles N3 (`e3t_zv300`, fw `01.00.0900`)** permanecen **idénticas al upstream** (verificado por SHA-256 binario de `s2_ap_hook_n3.bin` y pruebas de gate).  
> **Restricciones:** 0 acciones contra hardware físico · sin secretos ni rutas personales · sin `push` ni merge a `main` (auditoría e integración a cargo del coordinador).  
> **Propiedad de archivos:** `framework/sdr/s2_usb_bulk.{h,c}` (nuevos), `framework/sdr/s2_sdr_daemon.c`, `framework/sdr/s2_ap_hook.c`, `framework/mods/mods/analog-video/analog_video.c` y esta bitácora. Solo lectura: `framework/sdr/s2_mrc.h`, `s2_mrc.c`, `s2_vid_mode.*`, `test_s2_mrc.c`, `test_s2_vid_mode.c` (desarrollados en paralelo).  
> **Convención:** `✅ Confirmado` (con evidencia `ruta:línea`) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.

---

## 1. Reconocimiento y línea base (pre-cambios)

### 1.1 Contrato DSP de solo lectura (`framework/sdr/s2_mrc.h`)
- `✅ Confirmado` (`framework/sdr/s2_mrc.h:25-48`):
  - `S2_MRC_MAX_CHAINS = 4` (G3 quadversity `RXDFE0..3`).
  - `s2_mrc_chain_t { const int16_t *iq; size_t nsamp; float rssi_db; int valid; }`.
  - `s2_mrc_status_t { S2_MRC_OK = 0, S2_MRC_EINVAL = -1, S2_MRC_ENOCHAIN = -2 }`.
  - `s2_mrc_status_t s2_mrc_combine(const s2_mrc_chain_t *chains, size_t nchain, int16_t *out, size_t out_nsamp, float *combined_gain_db)`.
  - DSP puro, sin I/O de dispositivo; la implementación `s2_mrc.c` vive en rama paralela (el coordinador enlazará ambas ramas).

### 1.2 Herramientas locales verificadas (offline)
- `✅ Confirmado`: NDK r25c (`clang` 14.0.7 + `ld.lld` + `llvm-objcopy` + `aarch64-linux-android28-clang`) disponible para cross-compile `aarch64` (freestanding y Bionic API 28) y `armv7em-none-eabi` Cortex-M7.
- `✅ Confirmado`: `gcc 16.2.0` (MSYS2 UCRT64) disponible para pruebas de host.

### 1.3 Línea base antes de editar (commit `9463ccd`)
- `✅ Confirmado` — Compilación Cortex-M7 `s2_ap_hook.c` sin `-DTARGET_G3_1400` (**N3 baseline**):
  - Tamaño: `5,033 B`
  - SHA-256: `E8435DA2F166CBE9943F097699EC415F597256E1982A15FED24DBDFF28A464E0`
- `✅ Confirmado` — Compilación Cortex-M7 `s2_ap_hook.c` con `-DTARGET_G3_1400` (**G3 baseline**):
  - Tamaño: `5,103 B`
  - SHA-256: `C8AF1731A5C717C62FB124CED23CFAC8DA9B9487397F8D1C022C8A55981F44BA`
- `✅ Confirmado` — Test host existente `framework/mods/mods/analog-video/test_host.c`:
  - `137 checks, 0 failures (PASS)` (`gcc -std=c11 -O2 -Wall -Wextra -Werror`).

---

## 2. Plan de ejecución (4 pasos lógicos + commits incrementales)

1. **Paso 1 — `TODO(stage2-shared-usbfs)`:** Crear `framework/sdr/s2_usb_bulk.{h,c}` (freestanding Linux aarch64 direct syscalls + ops inyectables para host test, patrón idéntico a `dji_vop_display.{h,c}`) y migrar `s2_sdr_daemon.c` y `analog_video.c` para consumirlo sin duplicar `open_sparrow2_bulk10` / `s2_cmd`.
2. **Paso 2 — `TODO(mrc)`:** Cablear `s2_mrc_combine(...)` en `framework/sdr/s2_sdr_daemon.c` (G3 `g_is_g3 == 1` en modo AUTO quadversity sobre pares coherentes `0x0c` ANT2+ANT3 / `0x03` RX0+RX1 con detección ZOH y fallback seguro; N3 intacto en selección) y en `framework/sdr/s2_ap_hook.c` (solo bajo `#ifdef TARGET_G3_1400`, manteniendo `s2_ap_hook_n3.bin` byte-idéntico al baseline `E8435DA2...`).
3. **Paso 3 — `TODO(stage1-bringup)`:** Sustituir el chequeo pasivo en `analog_video.c:722,1280` por bring-up on-device de Sparrow2 para G3 (fast-path `CMD_PING` si ya está vivo; preflight read-only MULTI_BIN + `IM*H` v2 `plain_checksum`; soporte de helper externo opcional o secuencia C nativa `setprop` + `gpio0` + `die_probe` + `/dev/ttyS1` LK Band 4 + `s2_ap_hook_g3.bin` + restauración garantizada de `dji.sdrs_agent_service=1`).
4. **Paso 4 — `TODO(stage2-diversity-holdover)`:** Integrar diversidad automática vía `CMD_SCAN_CH` (reutilizando `framework/sdr/s2_diversity.h`: ANT2/ANT3 + G3 RX0/RX1 con echo-ack) y holdover FPV de 3 etapas en `analog_video.c:187,850`.

---

## 3. Registro incremental de avances

- **Paso 0 (2026-12-09):** ✅ Reconocimiento completado, contrato `s2_mrc.h` verificado, línea base N3 (`E8435DA2...`) y host test (`137/137 PASS`) registrados.
- **Paso 1 (2026-12-09) — `TODO(stage2-shared-usbfs)` ✅:**
  - Creado `framework/sdr/s2_usb_bulk.{h,c}` (freestanding aarch64 Linux `svc #0` sin libc, buffer dirent en stack thread-safe, `s2_usb_find_devnode`, `s2_usb_open_bulk10`, `s2_usb_close_bulk10`, `s2_usb_bulk_xfer`, `s2_usb_bulk_read_exact`, `s2_usb_cmd` y variantes `*_ops` para tests host).
  - Migrados `framework/sdr/s2_sdr_daemon.c` y `framework/mods/mods/analog-video/analog_video.c` (eliminando `TODO(stage2-shared-usbfs)` y ~100 líneas duplicadas).
  - Verificación offline (`-Wall -Wextra -Werror`): `s2_sdr_daemon` freestanding aarch64 (`124,016 B`) OK · `mod_analog_video.so` single-TU (`54,048 B`, exporta solo `wtfg3_mod_entry`) y multi-TU (`53,816 B`) OK · `analog-video/test_host.c` `137/137 PASS` · test host mock `s2_usb_bulk_ops_t` `PASS`.
  - Nota de integración para coordinador: al enlazar en modo multi-TU (`framework/sdr/build.sh`, `framework/mods/mods/analog-video/build.sh`, `framework/mods/Makefile`), añadir `framework/sdr/s2_usb_bulk.c` a la lista de fuentes.
- **Paso 2 (2026-12-09) — `TODO(mrc)` ✅:**
  - `framework/sdr/s2_sdr_daemon.c`: consume `s2_mrc.h` (`s2_mrc_combine(...)`, sin reimplementar el DSP MRC) estrictamente tras el gate `g_is_g3 == 1` (`s2_buildprop_is_g3() == 1`) en modo `AUTO` quadversity (`cur_ant == 0`): selecciona par coherente `0x0c` (`ANT2+ANT3`) vs `0x03` (`RX0+RX1`), detecta duplicación ZOH 2× en `bw=4`, desenrolla wrap circular en bloques de `8192` muestras con remoción de DC, invoca `s2_mrc_combine()` con fallback seguro a cadena única si retorna error, y muestra `MRC4:A2+A3` / `MRC4:R0+R1` (+ganancia dB) en HUD G3. **N3 (`g_is_g3 == 0`) permanece en selección 2CH idéntica al upstream y nunca llama a `s2_mrc_combine()`.**
  - `framework/sdr/s2_ap_hook.c`: solo bajo `#ifdef TARGET_G3_1400`, añade `IQ_FLAG_MRC_PAIR` (`0x40000000u`), documenta el flujo dual-pair RSSI → `s2_mrc_combine()` y cablea invocación opcional on-chip bajo `-DS2_AP_HOOK_ONCHIP_MRC`.
  - Verificación offline (`-Wall -Wextra -Werror`):
    - **N3 byte-idéntico ✅:** `s2_ap_hook_n3.bin` = `5,033 B`, SHA-256 `E8435DA2F166CBE9943F097699EC415F597256E1982A15FED24DBDFF28A464E0` (idéntico al baseline).
    - **G3 default ✅:** `s2_ap_hook_g3.bin` = `5,103 B`, entrada `0x00051000 T wtfg3_omc_hook`, `__bss` `0x61180000..0x61191004`.
    - **G3 on-chip MRC (`-DS2_AP_HOOK_ONCHIP_MRC`) ✅:** compila limpio contra `s2_mrc.h`, emite `U s2_mrc_combine`.
    - **`s2_sdr_daemon.c` aarch64 freestanding ✅:** `llvm-nm -u` muestra solo `fm_cvbs_*`, `s2_mrc_combine`, `s2_usb_*`; enlace de prueba con stub temporal en scratch produce binario estático ELF64 AArch64 (`128,664 B`) sin símbolos extra.
  - Nota de integración para coordinador: añadir `s2_mrc.c` (de la rama paralela) y `s2_usb_bulk.c` al comando de enlace de `s2_sdr_daemon` en `framework/sdr/build.sh`.
- **Paso 3 (2026-12-09) — `TODO(stage1-bringup)` ✅:**
  - `framework/mods/mods/analog-video/analog_video.c`: sustituye el chequeo pasivo en `av_stage_bringup()` / `av_dev_ensure_bringup()` por el bring-up on-device de Sparrow2 para G3 (`e3t_zv902`), port en C de `framework/sdr/s2_ap_bringup.py`:
    - Fast-path idempotente: si `usb0bulk10` ya responde `CMD_PING` (`status==0`), retorna `AV_OK` sin tocar `gpio0` ni `dji_sdrs_agent`.
    - Helper externo opcional (`AV_BRINGUP_HELPER_PATH`) si es ejecutable.
    - Preflight read-only previo a `gpio0`: `av_parse_profile_name()`, `av_imh_extract_plain_checksum()` (`@0x98`), `av_g3_verify_plain_checksums()` (con aviso `za530_lite`), `av_build_g3_stage_plan()` (12 imágenes `root`/`nvram`/`profile`), verificación de `die_probe` y `s2_ap_hook_g3.bin` (`<= 24 KiB` ITCM).
    - Secuencia C nativa (`fork`/`execv`, sin shell): `setprop dji.sdrs_agent_service 0`, pulso `gpio0`, `die_probe brload`, UART `/dev/ttyS1` (`921600 8N1` raw), 12× `fbflash`, check fail-closed OMC (`0x0000a625` en `0x894`), descarga/copia de `s2_ap_hook_g3.bin` a `0x51000` + parche `0x898`, expansión Band 4 G3 (`5470.5..5969.5 MHz`), arranque AP y restauración garantizada de `dji.sdrs_agent_service=1` en éxito y error.
  - Verificación offline (`-Wall -Wextra -Werror`): `mod_analog_video.so` single-TU (`70,032 B`, exporta solo `wtfg3_mod_entry`) y multi-TU (`69,720 B`) OK · `analog-video/test_host.c` `137/137 PASS` · test host de preflight Stage 1 `PASS`. `🟡` Pendiente verificación en hardware G3 (permisos SELinux de `dji_glasses` sobre `gpio0`/`/dev/ttyS1`/`setprop`).
- **Paso 4 (2026-12-09) — `TODO(stage2-diversity-holdover)` ✅:**
  - `framework/mods/mods/analog-video/analog_video.c`:
    - Reutiliza `framework/sdr/s2_diversity.h` tras el gate G3 (`p->g3_verified == 1`; N3 permanece fail-closed e intacto).
    - Añade `av_diversity_probe()` sobre `CMD_SCAN_CH`: sondea ANT2/ANT3 (`a2=0`) y, en G3, sondea RX0/RX1 (`a2=0x03`) exigiendo echo-ack en `res[0]` bits `[23:16]` para degradar limpiamente a 2CH en hooks legacy.
    - Resuelve `ant_mask` en `av_stage_capture_iq()` vía `s2_div_manual_ant_mask()` (`AV_ANT_AUTO`, `AV_ANT_ANT2`, `AV_ANT_ANT3`, y G3 `AV_ANT_RX0`/`AV_ANT_RX1`).
    - Implementa holdover FPV de 3 etapas en `av_stage_push_vop()` (paridad con `s2_sdr_daemon.c`): Etapa 1 (`<= 350 ms`, hold silencioso en mute O4 o nieve 25% en fade débil), Etapa 2 (`350..1500 ms`, nieve animada 55% en `holdover_fb` + sonda failover `CMD_SCAN_CH` tras `unlock_streak >= 2`), Etapa 3 (`> 1500 ms`, fallback SMPTE si está habilitado + sondas periódicas de recuperación). Sondeo periódico en lock (cada 6 frames si `< -68 dBm`, cada 18 si `>= -68 dBm`) y telemetría en `analog-video.status`.
  - Verificación final offline (`-Wall -Wextra -Werror`):
    - `mod_analog_video.so` aarch64 Bionic single-TU (`73,104 B`, exporta solo `wtfg3_mod_entry`) y multi-TU (`72,680 B`) OK.
    - `s2_sdr_daemon.c` + `s2_usb_bulk.c` aarch64 freestanding contra `s2_mrc.h` OK (0 warnings).
    - **Re-verificación N3 byte-idéntico ✅:** `s2_ap_hook_n3.bin` = `5,033 B`, SHA-256 `E8435DA2F166CBE9943F097699EC415F597256E1982A15FED24DBDFF28A464E0` (idéntico al baseline).
    - Tests host: `analog-video/test_host.c` `137/137 PASS` · `test_s2_diversity.c` `191/191 PASS` · `test_s2_shareram.c` G3 `43/43 PASS` & N3 `43/43 PASS` · test host dedicado Stage 2 diversity+holdover `PASS`.
    - Higiene de repositorio (`framework/mods/tools-dev/check_repo.py tree`): `OK: repository policy (tree, max 5 MiB per file).`

---

## 4. Pendientes para integración / hardware

- `🟡` **Integración de build (coordinador):** añadir `s2_usb_bulk.c` y `s2_mrc.c` (ya en `main`) al comando de enlace de `s2_sdr_daemon` en `framework/sdr/build.sh`, y añadir `s2_usb_bulk.c` a los builds multi-TU (`framework/mods/mods/analog-video/build.sh` y `framework/mods/Makefile`).
- `🟡` **Validación en hardware físico G3 (`e3t_zv902`):** confirmar permisos SELinux de `dji_glasses` (`dji_services`) sobre `/dev/bus/usb/*`, `gpio0`, `/dev/ttyS1` y `setprop`; confirmar orden `word0=RX0/word1=RX1` bajo `a2=0x03`, empaquetado single-chain `0x01`/`0x02` y coexistencia VOP `VIDEO0`.
- `🟡` **TODOs fuera del alcance de esta tanda (ya documentados en `analog_video.c`):** `TODO(stage3-pal-resolution-switch)`, `TODO(stage4-vop-coexistence)`, `TODO(ui-menu-ipc)`.

---

## 5. Commits

| Hash | Asunto |
|---|---|
| `2d2f8b4` | `docs(analog): initialize ANALOG_ONDEVICE_NEON log with baseline and plan` |
| `e23f5c6` | `feat(sdr,analog-video): extract shared usbfs bulk10 transport to s2_usb_bulk.{h,c}` |
| `25b583c` | `docs(analog): record Step 1 s2_usb_bulk extraction and verification in bitacora` |
| `1342d82` | `feat(sdr): wire G3-only MRC combining (s2_mrc_combine) in daemon and AP hook` |
| `bd27100` | `docs(analog): record Step 2 G3-only MRC wiring and N3 SHA-256 verification` |
| `f019f75` | `feat(analog-video): implement on-device Sparrow2 G3 Stage 1 bringup` |
| `1e3e7fa` | `docs(analog): record Step 3 Stage 1 on-device bringup in bitacora` |
| `05ebbee` | `feat(analog-video): stage2 diversity holdover ANT2/ANT3 (G3)` |
| *(este commit)* | `docs(analog): close Stage 2 diversity/holdover and final verification in bitacora` |

## Auditoría de integración (coordinador, 2026-12-09)

Rama integrada a `main` (merge `1574483`, `--no-ff`). Verificación independiente sobre el árbol ya integrado (con `s2_mrc.c` presente):

- **Host tests (gcc `-Werror`):** `test_s2_shareram` G3 **43/0** y N3 **43/0**; `test_s2_diversity` **191/0**; `test_s2_mrc` **35/0**; `test_s2_vid_mode` **40/0**; `analog-video/test_host` **137/0**. Todos PASS.
- **mod aarch64:** `mod_analog_video.so` compila con NDK r25c (`--target=aarch64-linux-android28`), exporta solo `wtfg3_mod_entry`. ✅
- **N3 byte-idéntico (por construcción):** en `s2_ap_hook.c`, la ruta MRC y el propio `#include "s2_mrc.h"` están tras `#if defined(TARGET_G3_1400) && defined(S2_AP_HOOK_ONCHIP_MRC)`; N3 (y el G3-default) no compilan ese código. Coherente con el SHA baseline `E8435DA2…`. (`arm-none-eabi-gcc` no disponible en este host para recomputar el bin Cortex-M7; el gating garantiza la identidad.)
- **Lane:** solo `s2_usb_bulk.{h,c}`, `s2_sdr_daemon.c`, `s2_ap_hook.c`, `analog_video.c` y esta bitácora.

### Pendiente CONFIRMADO (follow-up de especialista SDR)
`s2_sdr_daemon.c` incluye `s2_mrc.h` **sin guard** y llama `s2_mrc_combine()` de forma incondicional; `s2_mrc.c` depende de `<math.h>`/libm, pero el daemon se construye freestanding (`-ffreestanding -nostdlib`). Resultado: **el binario del daemon no enlaza con la ruta MRC** (`math.h` no encontrado / símbolo indefinido; `build.sh` tampoco añade `s2_mrc.c` al link del daemon). No afecta N3 ni el `mod_analog_video.so` (bionic, con libm). Opciones de cierre:
1. Dar a `s2_mrc.c` una ruta matemática sin libm (fixed-point / aproximaciones polinómicas para `log10`/`sqrt`/`sin`/`cos`), o
2. Guardar la ruta MRC del daemon tras un flag de compilación + enlazar un libm mínimo freestanding, y actualizar `framework/sdr/build.sh` para incluir `s2_mrc.c` en el link del daemon.

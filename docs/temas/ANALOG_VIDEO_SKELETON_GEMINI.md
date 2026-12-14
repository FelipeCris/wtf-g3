# Bitácora: Esqueleto del plugin `analog-video` (G3 `e3t_zv902`)

> **Rama:** `experiment/analog-video-skeleton-gemini` (worktree aislado)  
> **Dispositivo objetivo:** DJI Goggles 3 (`e3t_zv902`, builds `32055` / `01.00.1400` y `38460` / `01.00.1600`). Sin cambios a N3 ni otros dispositivos.  
> **Restricción de seguridad:** 100 % offline (compilación aarch64 NDK r25c + tests host). Cero acciones contra hardware físico. Sin secretos ni rutas personales.

---

## 1. Reconocimiento de fuentes de verdad (RE vs Código nuestro)

### 1.1 Evidencia de RE del firmware / OpenDJI (mapa de hardware, NO copiado de the third-party framework)
- ✅ **Confirmado** (`framework/vendor/opendji/findings/sdr/sparrow2-architecture.md:3-80`):
  - Sparrow2 ("C5") enumera en USB 3.0 interno como `2ca3:1020` (11 interfaces `ff/43/01`); interfaces `4, 7, 8, 9` las usa `dji_sdrs_agent`; **`iface 10` (`usb0bulk10`, `EP 0x0b` OUT / `0x8b` IN)** queda libre para el hook AP.
  - Reset por `/sys/class/gpio/gpio0` (`0 -> 11 ms -> 1`) lleva a BootROM `2ca3:0040`, handshake `brload` (`enuflag 0x7c2a5260`, `'D'->'J'->'I'`) → LK fastboot `18d1:d00d` + consola UART `/dev/ttyS1` (`921600 8N1`).
- ✅ **Confirmado** (`framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:3-95`):
  - Hook Cortex-M7 volátil en ITCM `0x00051000` (`.bss` en `0x61180000`), región MPU `R12` (`0x73000000`, 4 MiB SHARERAM RW), slot `do_system_init` en G3 `0x00000898` (`0x0000a625 -> 0x00051001`).
  - Band 4 expandida en LK ITCM (`5470.5–5969.5 MHz`, `NF 0x08ec..0x0adf`, fórmula `f_MHz = 5470.5 + (nf - 0x08ec)`).
  - **Regla crítica G3:** `CMD_SET_BW` restringido a `bw in {4, 5}` (`10 MHz` = `15.36 MSPS`, `20 MHz` = `30.72 MSPS`); `bw=3` dispara reset/timeout en G3.
  - **Formato de muestras RXDFE (`0x731d8000`, max `0x001e8000` B):** pares de 8 bytes (`word0 = ANT2 [I:s16, Q:s16]`, `word1 = ANT3 [I:s16, Q:s16]`). Con `bw=4`, usar antena simple (`ant=0x04` o `0x08`) evita duplicados ZOH y entrega `245,760` muestras (`0x001e0000` B = `16.00 ms` @ `15.36 MSPS`).
  - Ciclo idle O4 (`~51 ms` ON / `~60 ms` OFF): gestionable con flag `IQ_FLAG_WAIT_ACTIVE` (`0x80000000u`) en `CMD_IQ_CAPTURE` (`a3`) y `CMD_RESTORE_DIGITAL` (`cmd=14`) al salir.

### 1.2 Código nuestro / base MIT ya existente en `framework/` (a reutilizar, NO reimplementar)
- ✅ **Confirmado** (`framework/sdr/s2_ap_bringup.py:1-250`, `s2_ap_hook.c:26-233`):
  - Bringup G3 MULTI_BIN (`za530_pro` / `za530_lite`), preflight read-only con `IM*H` v2 `plain_checksum` invariante entre G3 `1400` y `1600`, protocolo `usb0bulk10` (`WTF-G3_MAGIC = 0x494a444fu`, comandos `CMD_PING=1`, `CMD_IQ_CAPTURE=5`, `CMD_TUNE_5G=9`, `CMD_SET_BW=10`, `CMD_SCAN_CH=11`, `CMD_IQ_STREAM_RAW=13`, `CMD_RESTORE_DIGITAL=14`).
- ✅ **Confirmado** (`framework/sdr/s2_usb3_ctl.c:48-121`, `framework/sdr/s2_sdr_daemon.c:87-405,805-895,1408-1498`):
  - Cliente `usbfs` (`USBDEVFS_CLAIMINTERFACE`, `USBDEVFS_BULK`), cálculo zero-copy de circular wrap (`calc_wrap_off`), gate `rms_x10 >= 80` y `h_gain >= 20`.
  - 🟡 **Observación de arquitectura:** `open_sparrow2_bulk10` y `s2_cmd` viven actualmente como funciones `static` dentro de ejecutables freestanding (`s2_usb3_ctl.c`, `s2_sdr_daemon.c`), no en una cabecera compartida. El esqueleto del plugin define un seam inyectable `av_radio_ops_t` con implementación `usbfs` mínima en dispositivo y marca `TODO(stage2-shared-usbfs)` para extraer `framework/sdr/s2_bulk10.{h,c}` en una iteración siguiente.
- ✅ **Confirmado** (`framework/sdr/fm_cvbs_demod.h:1-122`, `fm_cvbs_demod.c:1-120`):
  - API pública reutilizable directamente (freestanding, cero `libm`): `fm_cvbs_init()`, `fm_cvbs_process_i16()`, `fm_cvbs_process_i16_strided()`, `fm_cvbs_process_i8()`, `fm_cvbs_blit_640x360()`, framebuffer `d->fb` (`ARGB8888`, `640 x d->out_h`, 240 NTSC / 288 PAL).
- ✅ **Confirmado** (`framework/sdr/dji_vop_display.h:574-669`, `dji_vop_display.c:1-250`):
  - API pública reutilizable directamente (freestanding, cero `libm`, `_Static_assert` ABI C11, backend inyectable `dji_vop_ops_t` para host tests): `dji_vop_cfg_default()`, `dji_vop_query_features()`, `dji_vop_open()`, `dji_vop_close()`, `dji_vop_set_aspect()`, `dji_vop_push_argb()`, `dji_vop_acquire_slot()`, `dji_vop_submit_slot()`, `dji_vop_fill_smpte_bars()`.
  - Invariantes de seguridad: nunca invoca `DISP_VOP_S_TIMING` ni `DISP_VOP_PORT_ENABLE`; `Z-order = 0` bajo `GRAPH0` (orden 2) y `GRAPH1` (orden 1).
- ✅ **Confirmado** (`framework/mods/api.h:1-106`, `framework/mods/mods/menu-inject/mod.json`, `framework/buildkit/Build-Plugin.ps1`, `framework/install/Build-ModsBundle.ps1:71-92`):
  - Un plugin exporta únicamente `WTF-G3_MOD_API_EXPORT const wtfg3_mod_t *wtfg3_mod_entry(void)` (`WTF-G3_MOD_API_VERSION == 1`), usa `wtfg3_flag_enabled()` para flags runtime (`/data/local/tmp/wtfg3/rt-<id>`) y llama `wtfg3_health_frame()` al presentar cuadros.
  - Tanto `Build-Plugin.ps1` como `Build-ModsBundle.ps1 -Plugins analog-video` compilan únicamente `analog_video.c` sin pasar fuentes externas de `framework/sdr/`. Para garantizar compatibilidad con todos los caminos de build sin duplicar código ni dejar símbolos `fm_cvbs_*`/`dji_vop_*` sin resolver, `analog_video.c` incluye `../../../sdr/fm_cvbs_demod.c` y `../../../sdr/dji_vop_display.c` salvo que se compile con `-DWTF-G3_ANALOG_VIDEO_EXTERNAL_SDR` (usado por `Makefile`/`build.sh` para enlazado multi-TU).

---

## 2. Diseño del esqueleto `framework/mods/mods/analog-video/`

1. **`mod.json`**: metadatos del plugin siguiendo `menu-inject/mod.json` (`id: "analog-video"`, `so: "mod_analog_video.so"`, `default: false`).
2. **`analog_video.c`**:
   - Máquina de estados explícita para las 4 etapas:
     `AV_STAGE_IDLE → AV_STAGE_BRINGUP → AV_STAGE_RXDFE_CAPTURE → AV_STAGE_DEMOD_CVBS → AV_STAGE_VOP_DISPLAY` (+ `AV_STAGE_STOPPING`, `AV_STAGE_FAULT`).
   - Gate estricto G3 (`e3t_zv902`, builds `32055`/`38460`, fail-closed).
   - Validación y parsing de configuración/comandos (`analog-video.conf` / `analog.cmd`), conversión `MHz -> NF` (Band 4 `5470..5969 MHz`), restricción `bw in {4, 5}`, cálculo de circular wrap (`0x731d8000`).
   - Reutilización directa de `fm_cvbs_init` + `fm_cvbs_process_i16_strided` y `dji_vop_cfg_default` + `dji_vop_query_features` + `dji_vop_open` + `dji_vop_push_argb` + `dji_vop_fill_smpte_bars` + `dji_vop_close`.
   - `wtfg3_mod_entry` con hilo worker que vigila los flags runtime/persistentes y llama `wtfg3_health_frame()`.
   - `TODO(...)` explícitos documentando el pegamento pendiente (bringup on-device, extracción `s2_bulk10`, diversidad/holdover, cambio dinámico NTSC/PAL en VOP, verificación SELinux/`VIDEO0` en HW, puente menú/IPC).
3. **`test_host.c` (+ `test_host.sh`, `build.sh`)**:
   - Tests en host (sin hardware, compatibles con gcc Windows MSYS2 y Linux/WSL) que cubren: gate G3, validación de config/BW/NF, parser de comandos, circular wrap, transiciones de estados y fallos, y un **test end-to-end sintético** (I/Q NTSC FM sintético en formato 8 B SHARERAM con wrap circular → `fm_cvbs_process_i16_strided` real → `dji_vop_push_argb` real sobre mock `/dev/dji_display` + `/dev/ion` + teardown `CMD_RESTORE_DIGITAL` + `dji_vop_close`).

---

## 3. Registro de avances

- **Paso 1 (2026-12-09):** ✅ Reconocimiento de `framework/sdr/`, `framework/mods/`, `framework/buildkit/`, `framework/vendor/opendji/findings/sdr/` y herramientas locales (`gcc 16.2.0` MSYS2 + NDK r25c `clang 14.0.7` confirmados). Plan y bitácora creados.
- **Paso 2 (2026-12-09):** ✅ Creados `framework/mods/mods/analog-video/mod.json` y `framework/mods/mods/analog-video/analog_video.c` (máquina de estados de 4 etapas reutilizando directamente `fm_cvbs_demod.{h,c}` y `dji_vop_display.{h,c}`, gate estricto G3 `e3t_zv902` 32055/38460, `wtfg3_mod_entry` y TODOs explícitos).
  - ✅ Compilación aarch64 verificada vía `framework/buildkit/Build-Plugin.ps1 -Plugin framework/mods/mods/analog-video -OutName mod_analog_video.so -Werror`: **0 warnings**, ELF64 AArch64 DYN (`50,048` B), único símbolo dinámico exportado `wtfg3_mod_entry`, `DT_NEEDED` únicamente `[libdl.so]` y `[libc.so]` (bionic API 28; cero `libm.so`, cero libs propietarias DJI, cero símbolos SDR sin resolver).
- **Paso 3 (2026-12-09):** ✅ Creados `framework/mods/mods/analog-video/test_host.c`, `test_host.sh`, `build.sh` y añadidos targets aditivos `mod_analog_video.so` / `test-analog-video` en `framework/mods/Makefile` (rutas existentes de N3/G3 intactas).
  - ✅ **Host tests (`gcc 16.2.0 -std=c11 -O2 -Wall -Wextra -Werror`):** `analog-video host test: 129 checks, 0 failures (PASS)` — cubre gate G3, matemática Band 4 / guard `bw in {4,5}`, wrap circular SHARERAM, parsers `analog-video.conf` / `analog.cmd`, transiciones de fallo/recuperación, fallback SMPTE, y **pipeline end-to-end sintético** (I/Q NTSC FM 15.36 MSPS en ANT3 con DC offset + wrap circular → `fm_cvbs_process_i16_strided` real → `dji_vop_push_argb` real sobre mock `/dev/dji_display` + `/dev/ion` verificando contraste en plano Y NV12 + `wtfg3_health_frame` + teardown `dji_vop_close` + `CMD_RESTORE_DIGITAL`).
  - ✅ **Compilación multi-TU aarch64 (NDK r25c, `-DWTF-G3_ANALOG_VIDEO_EXTERNAL_SDR -Wall -Wextra -Werror`):** 0 warnings, único símbolo exportado `wtfg3_mod_entry`.
  - ✅ **Empaquetado (`framework/install/Build-ModsBundle.ps1 -Plugins analog-video`):** compila y empaqueta `mods/mod_analog_video.so` + `mods/analog_video.mod.json` + `MANIFEST.sha256` sin tocar `Build-ModsBundle.ps1` (artefactos temporales en `dist/` y `build/` limpiados tras verificar).
  - ✅ **Higiene de repo (`framework/mods/tools-dev/check_repo.py tree`):** `OK: repository policy (tree, max 5 MiB per file)` — sin secretos ni rutas personales.

---

## 4. Pegamento pendiente (TODOs marcados en `analog_video.c`)

| Marcador | Ubicación | Qué falta (🟡 pendiente de implementación/HW) |
|---|---|---|
| `TODO(stage1-bringup)` | `analog_video.c:723`, `1281` | Bringup on-device de Sparrow2 equivalente a `framework/sdr/s2_ap_bringup.py` (preflight `za530_pro` + `IM*H` plain_checksum, parada `dji_sdrs_agent`, pulso `gpio0`, `die_probe` brload, parche LK `/dev/ttyS1` Band 4 ITCM e inyección de `s2_ap_hook_g3.bin` en `0x00051000`). Actualmente solo verifica `CMD_PING` sin tocar `gpio0`. |
| `TODO(stage2-shared-usbfs)` | `analog_video.c:1169` | Extraer `open_sparrow2_bulk10` / `s2_cmd` de `framework/sdr/s2_usb3_ctl.c` y `s2_sdr_daemon.c` a una librería compartida `framework/sdr/s2_bulk10.{h,c}` y verificar permisos SELinux de `dji_glasses` (`dji_services`) sobre `/dev/bus/usb/<bus>/<dev>` (o fallback IPC a `s2_sdr_daemon` si se deniega). |
| `TODO(stage2-diversity-holdover)` | `analog_video.c:184`, `851` | Portar diversidad automática ANT2/ANT3 (`CMD_SCAN_CH` con histéresis) y holdover de 3 etapas / nieve analógica desde `framework/sdr/s2_sdr_daemon.c:1439-1484` tras validar vídeo en antena simple en G3. |
| `TODO(stage3-pal-resolution-switch)` | `analog_video.c:818` | Manejar dinámicamente cambios de altura NTSC (`640x240`) ↔ PAL (`640x288`) en el anillo ION VOP (p. ej. reservar `CVBS_OUT_H_MAX=288` + `DISP_VOP_OVL_SET_CROP`, o reabrir VOP al cambiar estándar). |
| `TODO(stage4-vop-coexistence)` | `analog_video.c:826` | Verificar en hardware G3 (primero con `dji_vop_probe --query` / `--bars`) si `VIDEO0` está libre con `dji_glasses` activo o requiere pausar el decodificador digital stock, y confirmar `Z-order=0` bajo `GRAPH0` (orden 2) / `GRAPH1` (orden 1). |
| `TODO(ui-menu-ipc)` | `analog_video.c:1353`, `1506` | Conectar `register_menu` con `menu-inject` y coordinar lectura de `/data/local/tmp/wtfg3/analog.cmd` con `analog-menu` / `s2_sdr_daemon` para evitar consumo duplicado. |

---

## 5. Commits

| Hash | Asunto |
|---|---|
| `7299cb7` | `docs(analog-video): create initial skeleton log and source reconnaissance` |
| `246125c` | `feat(analog-video): add G3 plugin skeleton orchestrating SDR->CVBS->VOP chain` |
| `8d7ea7f` | `test(analog-video): add host test suite, build scripts, and Makefile targets` |

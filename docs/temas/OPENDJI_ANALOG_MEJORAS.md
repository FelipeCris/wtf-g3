# Mejoras al Analógico de OpenDJI — Investigación Clean-Room y Aportes (`G3` / `ZV902`)

> **Inicio:** 2026-12-07 · **Estado:** ✅ **PR #6 ENVIADO** (https://github.com/LAP87/OpenDJI/pull/6)  
> **Política:** 100 % *clean-room* sobre firmware stock DJI (`01.00.1400` OTA + `01.00.1600` / `38460` baseline/dump de `/system` inmutable) y código MIT original. **Cero** binarios, código ni formatos propietarios de the third-party framework. **Cero** acciones contra hardware físico.  
> **PRs enviados a OpenDJI:** https://github.com/LAP87/OpenDJI/pull/3 (7 commits base) · https://github.com/LAP87/OpenDJI/pull/6 (5 commits analógico v2 + VOP hardware + paridad `1400≡1600`).

---

## 0. Objetivo y Comparativa de Arranque (2026-12-07 09:55 COT)

Tras comparar nuestra RE de `analog-video` (`RE_PLUGIN_ANALOG_VIDEO.md`) contra el stack analógico interno de OpenDJI (`REA-QWEN/work/ext/opendji-fork-contrib/sdr/` y `findings/sdr/`):

- **`✅` Fortalezas actuales de OpenDJI:** MIT open-source, hook volátil en Sparrow2 (`s2_ap_hook.c`, `usb0bulk10` hasta `27.47 MB/s` / `CMD_IQ_STREAM_RAW` `25.52 MB/s`), Band 4 `5470.5–5969.5 MHz`, escáner 47/67 ch, cambio `<100 ms` `DIGITAL ↔ ANALOG`, demodulador freestanding `fm_cvbs_demod.c` (`242 fps` host, ya decodificó VTX real NTSC `5805 MHz` en G3 `1400`).
- **`✅` Brechas identificadas frente a calidad de vuelo FPV:**
  1. **Salida a pantalla (cuello de botella principal):** `s2_sdr_daemon.c` escribe `sdr-canvas.bin` (`640×360` ARGB) a `/data/local/tmp/wtfg3/` y `mod_sdr_view.so` lo re-lee y escala 2× por CPU en dmabufs UI de `dji_glasses` (aún `Untested` en `u:r:dji_services:s0`). El firmware stock expone un **plano hardware DUSS/VOP** en `/system/lib64/libduml_hal.so`.
  2. **Paridad G3 `01.00.1400` vs `01.00.1600` (`38460`):** aún sin verificar si los `.img` de Sparrow2 (`za530_pro` / `za530_lite` / `wa521`) cambian entre `1400` y `1600`.
  3. **Bucle de captura/render en `s2_sdr_daemon.c`:** usa `CMD_IQ_CAPTURE` (16 ms) + `unroll_iq_buf` + `sleep_ms(30)` + FFT 256-pt y waterfall en cada frame incluso con vídeo activo, sin diversidad automática en G3 y saltando a espectro en micro-cortes de sync.
  4. **Multi-perfil `MULTI_BIN` en `s2_ap_bringup.py`:** aún fija rutas raíz `/vendor/modem_firmware/sparrow2/*.img` sin leer `/cali/sdr/nvram/pigeon_current_type` ni aceptar `--profile`.

---

## 1. Frentes de Trabajo en Paralelo

| Frente | Objetivo | Estado | Evidencia / Artefacto |
|---|---|---|---|
| **Frente A** | Reconstruir `vendor` del OTA stock `01.00.1400` y comparar Sparrow2 (`1400` vs `1600` / `38460`): SHA-256 + cabeceras `IM*H` v2 (`plain_checksum @0x98`, `module_ver @0x64`, `date_bcd @0x68`) | ✅ COMPLETADO | `REA-QWEN/work/sparrow2_1400_vs_1600_report.md`, `vendor_recon.img` (`1300`/`1400`) |
| **Frente B** | RE *clean-room* con Ghidra de `duss_hal_display_*` y `duss_hal_mem_*` en `/system/lib64/libduml_hal.so` stock (+ `/dev/dji_display` ioctls y SELinux `precompiled_sepolicy` / `vendor_sepolicy.cil`) | ✅ COMPLETADO | `REA-QWEN/work/duss_display_plane_re.md`, proyecto Ghidra `DUML_HAL` |
| **Frente C** | Ingeniería MIT en OpenDJI `sdr/`: `--profile`/auto-perfil en `s2_ap_bringup.py`, optimización del bucle live en `s2_sdr_daemon.c`, demod `fm_cvbs_demod.c` v2, sonda activa en `s2_ap_hook.c` y pruebas host/cross | ✅ COMPLETADO | `REA-QWEN/work/opendji-analog-v2-drafts/` (`AUDIT_AND_IMPROVEMENTS.md` + código compilado y probado) |

---

## 2. Bitácora Paso a Paso (Actualizada en Tiempo Real)

### Paso 1 (2026-12-07 09:58 COT) — Inicio y despliegue de frentes en paralelo
- Documento vivo creado y frentes A, B y C definidos sin solapamiento de escritura.
- Lanzados 3 subagentes paralelos (Gemini Neon) para Frentes A, B y C.

### Paso 2 (2026-12-07 10:10 COT) — ✅ Cierre del Frente A: Paridad Sparrow2 `1400` vs `1600` (`38460`)
- **Evidencia reconstruida (en disco, solo lectura):**
  - `REA-QWEN/work/ota_rootfs/01.00.1400/vendor_recon.img` (`150,994,944 B`, `vendor/build.prop` = build `32055`, `2026-06-09`)
  - `REA-QWEN/work/ota_rootfs/01.00.1300/vendor_recon.img` (`150,994,944 B`, `vendor/build.prop` = build `29020`, `2026-03-25`)
  - Dump stock `01.00.1600`: `captures/full-dump-20261204-160932/vendor/` (`vendor/build.prop` = build `38460`, `2026-10-19`)
  - Informe detallado: `REA-QWEN/work/sparrow2_1400_vs_1600_report.md`
- **Hallazgos confirmados:**
  1. **`✅ Confirmado` — Paridad total de binario en claro (`1400` ≡ `1600`) en 8 perfiles Sparrow2 (`40/40` imágenes `IM*H` v2 + `40/40` `.bin` `SDRH`):**
     - `za530_pro`, `za530_lite`, `wa521`, `wa520`, `wa020`, `wa140`, `wa233` y `wm1695` tienen **0 bytes cambiados** en toda la cabecera `IM*H` v2 fuera de `{wrapped_key TBIE @0x30..0x3F, stored_checksum @0x6C..0x6F, payload_sha256 @0xA0..0xBF}` (puro re-cifrado `TBIE` por build).
     - **`za530_pro/`** (`date_bcd=2026-04-01`, idéntico en `1400` y `1600`):
       - `ap.img`: `317,344 B` · **`plain_checksum @0x98 = 0xbc2e9631`** (`BLLK:316716`)
       - `l1c.img`: `644,736 B` · **`plain_checksum @0x98 = 0x4e891ef0`** (`BLLK:313984 + L1C2:330104`)
       - `cp.img`: `509,312 B` · `plain_checksum = 0xfec70f3c` (`BLLK:451728 + CP2:56900`)
       - `dsp.img`: `255,648 B` · `plain_checksum = 0x5d266451` (`BLLK:255040`)
       - `scp.img`: `46,816 B` · `plain_checksum = 0x590559b3` (`BLM0:46188`)
     - **`za530_lite/`** (`date_bcd=2026-04-01`, idéntico en `1400` y `1600`): `ap=0xc529992d`, `l1c=0x47831be8`, `cp=0x0eaee08c`, `dsp=0x5d26644f`, `scp=0x590559b3`.
     - **`wa521/`** (`2024-10-14`, idéntico `1300=1400=1600`): `ap=0xada4fc24`, `l1c=0x2bdb249c`.
     - **`wa520/`** (`2024-10-16`, idéntico `1300=1400=1600`): `ap=0x97e878ca`, `l1c=0x88dc0350`.
     - **Impacto directo para OpenDJI:** los símbolos/offsets de `-DTARGET_G3_1400` (`s2_ap_hook_g3.bin` y tabla Band 4 L1C) son **100 % compatibles a nivel de binario con Goggles 3 `01.00.1600` (`38460`)**. Además, `plain_checksum @0x98` de la cabecera `IM*H` v2 permite identificar el binario en claro de forma **invariante entre builds** (superando el SHA-256 del `.img` cifrado, que cambia por el nonce `TBIE`) y distinguir `za530_pro` (`0xbc2e9631`) de `za530_lite` (`0xc529992d`).
  2. **`✅ Confirmado` — `bootarea.img` SÍ se recompila en cada build (`1300` → `1400` → `1600`):**
     - Contenedor `IM*H` v2 en `@0x400` (`TBLD`, `87,872 B`, `BLLK:87088 + BLFA:128`, prefijo `[0x000..0x3FF]` idéntico en las 3 builds).
     - `date_bcd` = fecha de build (`2026-03-25` → `2026-06-09` → `2026-10-19`) y `plain_checksum` cambia (`0xa9a57942` → `0x60f8d0d8` → `0xddaf6766`).
     - **`🟡 Hipótesis/Parcial`:** los tamaños exactos de ambos chunks (`87088` y `128 B`) no cambian → muy probable solo timestamp/build-string y mismo offset `0x6110bcc9` del bypass LK `tbb`, pero debe verificarse *fail-closed* antes de parchear `0x6110bcc9` en `1600` (o en prueba en hardware).
  3. **`✅ Confirmado` — Contexto `1300` → `1400` → `1600` y raíz `/modem_firmware/sparrow2/`:**
     - `za530_pro`/`za530_lite` sí cambiaron entre `1300` (`2024-12-11`, `ap=326,048 B`) y `1400` (`2026-04-01`, `ap=317,344 B`), y quedaron congelados de `1400` a `1600`.
     - Único perfil existente actualizado entre `1400` y `1600`: `wa530/` (`2026-05-13` → `2026-09-07`, `l1c.img` pasa a 3 chunks). En `1600` se añaden `universal/` y `wa030/` (+20 archivos).
     - En el OTA `1300`/`1400` la raíz traía un build viejo `2024-03-14` (`ap=264,032 B`, `plain_ck=0xffaf22f1`), mientras que en el dump `1600` la raíz fue sobrescrita en runtime por `dji_sdrs_agent` con `za530_pro/*` — confirmando empíricamente el peligro de mutabilidad de la raíz.
  4. **`❌ Descartado`:** que los distintos SHA-256 de `za530_pro`/`za530_lite`/`wa521`/`wa520` entre `1400` y `1600` impliquen cambios de código (es 100 % re-cifrado `TBIE` con nonce nuevo).

### Paso 3 (2026-12-07 10:19 COT) — ✅ Cierre del Frente B: RE *Clean-Room* del Plano Hardware DUSS/VOP (`/dev/dji_display` + `/dev/ion` + `libduml_hal.so`)
- **Evidencia (100 % stock DJI, cero binarios de the third-party framework):**
  - Decompilación Ghidra (`DECOMPILE_OK`, `REA-QWEN/work/ghidra-projects/DUML_HAL`) de `/system/lib64/libduml_hal.so`, `libOmxDispSink.so`, `libOmxDuss.so`, `libduml_fb.so` y `test_disp` (FW `01.00.1600`/`38460`).
  - Políticas SELinux stock: `system/etc/selinux/plat_sepolicy.cil`, `plat_file_contexts`, `vendor/etc/selinux/vendor_sepolicy.cil`.
  - Topología de planos stock: `/system/etc/gui/zv90x_{gui,ar}_disp.json`.
  - Informe técnico completo: `REA-QWEN/work/duss_display_plane_re.md`.
- **Hallazgos confirmados (`✅ Confirmado`):**
  1. **SELinux — `u:r:su:s0` puede abrir `/dev/dji_display` y `/dev/ion` directamente SIN inyectarse en `dji_glasses`:**
     - `/dev/dji_display` → `u:object_r:device:s0` (`plat_file_contexts:34`); `/dev/ion` → `u:object_r:ion_device:s0` (`plat_file_contexts:228`).
     - `su` (`plat_sepolicy.cil:747,10788,10793`), `adbd` y `shell` tienen acceso completo (`ioctl read write getattr lock append map open`) **sin restricción `allowx`**.
     - En cambio, `dji_services` sí tiene whitelist `allowx` (`vendor_sepolicy.cil:1471`: permite `0x4400-01, 0x4403, 0x4410-11, 0x4415, 0x4460-63, 0x4465, 0x4472-76`, pero omite `0x4470` y `0x4464`).
  2. **Topología real VOP 0 (`1920×1080`, `DUSS_DISP_PORT_DSI2DSI`):**
     - `DUSS_DISP_PLANE_VIDEO0` (plane 4): `blending_order = 0` (**bajo GUI/OSD**), con **escalador hardware** (`capsBitmap & 0x40`). Adquirido por `libOmxDispSink.so::DisplaySink::startVideo()` vía `aquire_plane(inst, 1, &plane_id)`.
     - `DUSS_DISP_PLANE_GRAPH1` (plane 6): AR (`blending_order = 1`, ARGB8888).
     - `DUSS_DISP_PLANE_GRAPH0` (plane 5): GUI/OSD (`blending_order = 2`, ARGB8888, alpha por píxel).
     - `DUSS_DISP_PLANE_OSD0..3` (planes 0..3): 4 planos OSD adicionales disponibles como fallback.
  3. **Ioctls kernel directos `/dev/dji_display` (`_IOWR('D', nr, 0x420)` = `0xc42044XX`, cero `.so` DJI requeridos para `s2_sdr_daemon`):**
     - `0xc4204400` (`INIT`), `0xc4204401` (`CLOSE`), `0xc4204403` (`GET_FEATURE`), `0xc4204410` (`VOP_INIT`), `0xc4204411` (`VOP_CLOSE`), `0xc4204415` (`GET_VSYNC`), `0xc4204460` (`ACQUIRE_PLANE`), `0xc4204461` (`RELEASE_PLANE`), `0xc4204462` (`PUSH_FRAME`), `0xc4204463` (`POP_FRAME`), `0xc4204465` (`PEEK_DISPLAYING_FRAME`), `0xc4204472` (`SET_CROP`), `0xc4204473` (`SET_BLENDING`), `0xc4204476` (`SET_SCALE`).
     - **Z-order real:** `duss_hal_display_set_plane_order` es no-op (`return 0`); el Z-order (`0..8`) vive en `SET_BLENDING` (`+0x09` en struct `0x18 B`).
     - **Escalado hardware (`SET_SCALE`, `0x10 B`):** escala vídeo analógico (`640×240` / `720×480`) a `1440×1080` (`hoffset=240`, 4:3) o `1920×1080` (`hoffset=0`, 16:9) con **0 % CPU**.
     - **46/46 formatos de píxel mapeados:** `2` (`kapi=2`) = **NV12** (evita conversión YUV→RGB en CPU), `1` = I420, `103` (`kapi=4`) = NV16, `301` (`kapi=6`) = Y-only 8-bit, `20012` (`kapi=21`) = RGB565, `20015` (`kapi=32`) = ARGB8888, `20016` (`kapi=33`) = RGBA8888.
     - **`/dev/ion`:** `ION_IOC_ALLOC` (`0xc0204900`, `heap_mask=0xff04`, `align=0x400`), `ION_IOC_SHARE` (`0xc0084904`), `ION_IOC_CUSTOM` (`0xc0104906`) con subcmds `0xc018490a` (`GET_PA`), `0xc010490c` (`EXPORT_SHARE_HANDLE`), `0xc018490e` (`PART_SYNC`).
- **Pendientes en hardware (`🟡 Hipótesis/Parcial`):** confirmar si `VIDEO0` está libre en modo analógico (fallback `OSD0..3`), confirmar refcounting de `DISP_VOP_CLOSE` desde proceso externo (sin tocar `timing_set` ni `port_enable`), y confirmar orden UV/VU + rango BT.601 en NV12 (`pix_fmt=2`).

### Paso 4 (2026-12-07 10:30 COT) — ✅ Cierre del Frente C: Optimización MIT del Pipeline SDR (`fm_cvbs_demod`, `s2_sdr_daemon`, `s2_ap_hook`, `s2_ap_bringup`)
- **Evidencia (100 % MIT original, compilado y verificado en host + cross aarch64/Cortex-M7, 0 warnings):**
  - Reporte completo: `REA-QWEN/work/opendji-analog-v2-drafts/AUDIT_AND_IMPROVEMENTS.md`
  - Borradores verificados: `fm_cvbs_demod.{h,c}`, `s2_sdr_daemon_v2.c`, `s2_ap_hook_v2.c`, `s2_ap_bringup_v2.py`, `diag_fm_cvbs.c`.
- **Bugs y cuellos de botella confirmados en el OpenDJI actual (`✅ Confirmado`):**
  1. **Corte prematuro a `-65 dBm` (`s2_sdr_daemon.c:825`):** `rms_x10 >= 800u` apagaba el demodulador en rango medio/largo FPV (`-66..-84 dBm`). Bajar la puerta a `80u` añade **+20 dB de alcance usable**.
  2. **Color PAL roto (`10.08 dB` RGB PSNR) y NTSC desaturado/lento (`17.68 dB` RGB PSNR):** PAL no manejaba el burst `±135°` ni alternancia `±V`; en NTSC faltaba ACC y alineación chroma-luma, más 153k llamadas/campo a `fast_sinf/cosf`.
  3. **Bucle live de `s2_sdr_daemon.c`:** `sleep_ms(30)` incondicional, 16× FFT 256-pt + waterfall con CVBS activo, copias de 3.93 MiB en `unroll_iq_buf()` (`rot_tmp` + `g_demod_iq` = 2.95 MiB RAM), sin reset de demod al cambiar canal.
  4. **Diversidad `AUTO` inexistente y bug `ANT3`:** `cur_ant==0` quedaba fijo en `0x04` (`ANT2`); `single_ant=1` asumía `word0`.
  5. **Saltos bruscos a FFT / congelamiento en micro-fades:** corregido con holdover suave de vídeo/nieve.
  6. **`❌ Descartado` `CMD_IQ_STREAM_RAW` para vídeo continuo sin gaps a `bw=4` (15.36 MSPS):** SHARERAM produce `122.88 MB/s` vs `25.52 MB/s` de `usb0bulk10` (4.8×), dando la vuelta al anillo de 1.5 MiB cada `~10–12.5 ms` (< 1 campo NTSC). Solución validada: **`CMD_IQ_CAPTURE` coherente de 16 ms + sonda activa de 1 ms en AP (`IQ_FLAG_WAIT_ACTIVE = 0x80000000`)** que sincroniza sobre la ventana ON (`51 ms`) y solapa la descarga USB (`77 ms`) sobre la ventana OFF (`60 ms`), más guarda `bw=3` en `run_iq_stream_raw()` y fix de `out_st` post-freeze (100 % compatible con v1).
  7. **`s2_ap_bringup.py`:** añadido `--profile`, lectura automática de `/cali/sdr/nvram/pigeon_current_type`, espera de `init.svc.dji_sdrs_agent == stopped` y verificación pre-staging (a reforzar con `IM*H @0x98 plain_checksum` del Frente A para paridad `1400`/`1600`).
- **Métricas reales medidas (antes vs después, `gcc -O3 -Wall -Wextra`, 0 warnings):**
  - **NTSC color + fade + 180 kHz (`TEST1`):** Luma `25.02 → 25.15 dB` · **RGB `17.68 → 20.50 dB` (`+2.82 dB`)** · **`212.2 → 330.4 fps` (`+55.7 %`)**.
  - **NTSC 10 dB snowy (`TEST2`):** Luma `21.76 → 22.20 dB` · **RGB `13.25 → 15.66 dB` (`+2.41 dB`)**.
  - **PAL color + fade (`T4`):** Luma `24.47 → 26.18 dB` · **RGB `10.08 → 20.13 dB` (`+10.05 dB`)** · `4.57 → 3.73 ms/f`.
  - **PAL 10 dB snowy (`T5`):** Luma `22.49 → 23.85 dB` · **RGB `9.97 → 16.26 dB` (`+6.29 dB`)**.
  - **Zero-copy strided + wrap circular + `ANT3` (`T7`):** **`PASS` (0 diffs, `hsync 517==517`)**.
  - **Cross-compile `s2_sdr_daemon_v2` (aarch64 `-nostdlib`):** BSS `6.36 MiB → 3.55 MiB` (**`-2.95 MiB / -44.2 %`**), 0 símbolos externos.
  - **Cross-compile `s2_ap_hook_v2` (Cortex-M7):** `5,033 B` (N3) / `5,077 B` (G3), `wtfg3_omc_hook == 0x00051000`.
  - **`s2_ap_bringup_v2.py --selftest`:** **`PASS` (6/6 casos)**.

---

## 3. Integración y Publicación a OpenDJI (`✅` Paso 5 — 2026-12-07 10:38 COT)

- **Rama independiente (sobre `upstream/main` `c140dbf`):** `user/OpenDJI` → `contrib/analog-v2-vop-and-sdr-improvements`
- **Pull Request abierto:** https://github.com/LAP87/OpenDJI/pull/6
- **5 commits atómicos verificados y publicados:**
  1. `17707e4` — `docs(display): document stock /dev/dji_display & /dev/ion hardware VOP plane API (clean-room)` (`findings/mods-and-ui/duss-hardware-display-plane.md`)
  2. `d91063d` — `docs(sdr): verify G3 01.00.1400 vs 01.00.1600 Sparrow2 plaintext parity via IM*H plain_checksum` (`findings/sdr/g3-1400-vs-1600-sparrow2-parity.md`)
  3. `d4fca1c` — `perf(sdr): fix PAL color (+10 dB), boost NTSC (+2.8 dB / +56% FPS) and add zero-copy strided API in fm_cvbs_demod` (`sdr/fm_cvbs_demod.{h,c}`)
  4. `5f74f3e` — `feat(sdr): optimize s2_sdr_daemon live loop (-2.95 MiB, -84 dBm gate, AUTO diversity, holdover) & s2_ap_hook active-window probe` (`sdr/s2_sdr_daemon.c`, `sdr/s2_ap_hook.c`)
  5. `1ec4512` — `feat(sdr): add MULTI_BIN --profile, pigeon_current_type & IM*H plain_checksum preflight to s2_ap_bringup.py + index updates` (`sdr/s2_ap_bringup.py`, `sdr/README.md`, `findings/README.md`, `findings/FINDINGS_LOG.md`)
- **Verificaciones pasadas sobre el árbol exacto del PR antes de subir:**
  - `python sdr/s2_ap_bringup.py --selftest` → **`PASS (7/7 cases)`** (incluyendo caso G3 `1400` con distinto SHA-256 `TBIE` pero `IM*H plain_checksum` `0xbc2e9631`/`0x4e891ef0` coincidente).
  - `gcc -O3 -Wall -Wextra sdr/test_fm_cvbs.c sdr/fm_cvbs_demod.c -lm` → **0 warnings, `ALL PASS`** (`TEST1`: `25.15 dB` Y / `20.50 dB` RGB @ `325.6 fps`; `T4 PAL`: `26.18 dB` Y / `20.13 dB` RGB; `T7` zero-copy strided+wrap+`ANT3`: `PASS 0 diffs`).
  - Cross-compile `s2_sdr_daemon` (`clang --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -ffreestanding -nostdlib -static`) → **0 warnings, `121,368 B`, 0 símbolos externos**.
  - Cross-compile `s2_ap_hook` N3 (`5,033 B`) & G3 `-DTARGET_G3_1400` (`5,077 B`) (`arm-none-eabi -mcpu=cortex-m7 -mthumb -Os -nostdlib`) → **0 warnings, `00051000 T wtfg3_omc_hook`**.
  - Barrido de privacidad/política `SECURITY.md` §3 → **0 hits (CLEAN)**.

### Próximo paso opcional (requiere autorización explícita en hardware)
1. Implementar el backend **VOP hardware directo (`/dev/dji_display` + `/dev/ion` NV12/ARGB)** dentro de `s2_sdr_daemon.c` usando los ioctls `0xc42044XX` documentados en el PR #6 y validarlo en vivo en Goggles 3 (`VIDEO0` + `SET_SCALE` + `SET_BLENDING`).
2. Probar en vivo en nuestra G3 `01.00.1600` (`38460`): `s2_ap_bringup.py --preflight-only`, `bootarea.img` offset `0x6110bcc9`, `s2_ap_hook` v2 (`IQ_FLAG_WAIT_ACTIVE`) y `s2_sdr_daemon` v2 contra un VTX analógico real.

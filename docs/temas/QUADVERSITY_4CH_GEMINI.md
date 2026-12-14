# Bitácora: Diversidad de 4 cadenas en DJI Goggles 3 ("Quadversity" AUTO 4CH)

> **Fecha:** 2026-12-09 · **Rama:** `experiment/quadversity-4ch-gemini` (worktree aislado)  
> **Alcance hardware:** **DJI Goggles 3 (`e3t_zv902`, fw `01.00.1400`/`01.00.1600`)**. Las rutas de **Goggles N3 (`e3t_zv300`, `01.00.0900`)** permanecen **estrictamente en 2 cadenas (`ANT2`/`ANT3`), idénticas al upstream**, demostrado por tests host paso-a-paso y binario Cortex-M7 bit-a-bit idéntico.  
> **Alcance funcional de este paso:** **selección de 1 mejor cadena entre 4** en G3 (`AUTO 4CH`, concepto de referencia externa citado abajo). **MRC (combinación coherente en vez de selección) NO forma parte de este paso** y queda marcado explícitamente como `TODO(mrc)` para una iteración posterior.  
> **Restricciones:** 0 acciones contra hardware físico (Felipe re-prueba) · sin secretos/seriales/boot_id/claves/rutas de usuario · sin push (a cargo del coordinador).  
> **Convención:** `✅ Confirmado` (con evidencia `ruta:línea`) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.

---

## 1. Auditoría RE previa (Paso 1): `ant_mask` de las 4 cadenas y alcance de `CMD_SCAN_CH`

### 1.1 Evidencia de hardware y máscaras `ant_mask` (4 bits en `RXDFE_DUMP_CTRL`)

| Hecho / Elemento | Certeza | Evidencia (`ruta:línea`) | Procedencia |
|---|---|---|---|
| **G3 tiene 4 cadenas RX activas en 5.8 GHz (`RXDFE0..3`)** | `✅ Confirmado` | `framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:90` (`RXDFE0..3` en `0x520410b8..40b8` laten a `1000 Hz`; captura `ant=0x03` = `RXDFE0+1` captó VTX NTSC real `5805 MHz`, `rms ~ 1219/1252`, H-sync `15.5 kHz` `8.1x` sobre ruido); consolidado en `docs/temas/THIRD-PARTY_DIVERSITY_ANALISIS_SOL.md:5,13`. | Nuestra RE propia (base vendorizada `LAP87/OpenDJI @ c140dbf` + auditoría interna). |
| **N3 solo tiene 2 cadenas activas (`RXDFE2/3`); `RXDFE0/1` están idle** | `✅ Confirmado` | `framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:34` (`RXDFE2` `0x52043000` / `RXDFE3` `0x52044000` laten a `1000 Hz`; `RXDFE0/1` permanecen en `+0xb8 == 0`). **Implica que el modo 4 cadenas debe llevar gate estricto `s2_buildprop_is_g3() == 1`.** | Nuestra RE propia (`rxdfe-and-iq-streaming.md:34`). |
| **`RXDFE_DUMP_CTRL` usa `ant_mask` de 4 bits en bits `[19:16]` (`+0x30` del descriptor)** | `✅ Confirmado` | `framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:40-44,93` (`0x71202e64` en N3, `0x71203634` en G3; escritura `1 \| (tap << 8) \| (ant_mask << 16)`); `framework/sdr/s2_ap_hook.c:58-63,562`. | Nuestra RE propia. |
| **Máscaras confirmadas en vivo: `0x04` (`ANT2`/`RXDFE2`), `0x08` (`ANT3`/`RXDFE3`), `0x0c` (`RXDFE2+3`), `0x03` (`RXDFE0+1`)** | `✅ Confirmado` | `framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:43,90-91`. Con `0x04` o `0x08` a `bw=4` (`15.36 MSPS`), el DMA emite muestras sin duplicado ZOH; con `0x0c` el par de 8 B es `word0=ANT2`, `word1=ANT3` (`rxdfe-and-iq-streaming.md:63-66`). | Nuestra RE propia. |
| **Máscaras individuales `0x01` (`RX0`/`RXDFE0`) y `0x02` (`RX1`/`RXDFE1`) y orden `word0/word1` bajo `0x03`** | `🟡 Hipótesis/Parcial` | Inferidas por simetría directa del campo de 4 bits (`0x03 = 0x01 \| 0x02`, igual que `0x0c = 0x04 \| 0x08`) y coherentes con la referencia externa `AnalG3N` (`docs/temas/ANALG3N_ANALISIS_GEMINI.md:124`, `AUTO 4CH` sobre `ANT2, ANT3, RX0, RX1`). **Hueco abierto:** en nuestra RE solo se verificó en vivo el par `0x03`, NO las capturas individuales `0x01`/`0x02` ni el orden exacto `word0=RX0` / `word1=RX1` ni si `0x01`/`0x02` evitan ZOH a `bw=4` igual que `0x04`/`0x08`. Marcado `TODO(hw-verify)` en código. Nota: `process_iq_frame()` (`framework/sdr/s2_sdr_daemon.c:906`) ya auto-detecta el slot activo (`word0` vs `word1` por RMS) en capturas `single_ant=1`, y `quick_iq_ac_mag()` (`framework/sdr/s2_ap_hook.c:258-291`) revisa ambas palabras. | Inferencia RE propia + idea externa citada (**AnalG3N**, licencia MIT, autor `0x796935`, `https://codeberg.org/yi5/AnalG3N`, sin copia de código). |

### 1.2 Auditoría de `CMD_SCAN_CH` previa al cambio

- `✅ Confirmado (en código)` — **Antes de este cambio, `CMD_SCAN_CH` solo medía 2 cadenas (`0x0c` = `ANT2`/`ANT3`):**
  - En `framework/sdr/s2_ap_hook.c:788-846` (pre-cambio), `CMD_SCAN_CH` fijaba `ant_mask = 0x0cu` e ignoraba `req->a2` y `req->a3`, devolviendo `res[8] = { cur, lock_ms, nsamp, st, rms2_x100, pk2, rms3_x100, pk3 }`.
  - Todos los llamadores existentes (`s2_sdr_daemon.c` y `s2_usb3_ctl.c`) enviaban `a2 = 0, a3 = 0`.
- `✅ Confirmado (en código)` — **Detección G3 vs N3 reutilizada:**
  - `framework/sdr/s2_shareram.h:94-126` (`s2_buildprop_is_g3()`) devuelve `1` para G3 (`e3t_zv902`), `0` para N3 (`e3t_zv300`) y `-1` si falta o no coincide.

---

## 2. Cambios implementados (código nuestro, clean-room)

| Archivo | Propósito y cambios clave | Alcance N3 vs G3 |
|---|---|---|
| *(nuevo)* [`framework/sdr/s2_diversity.h`](../../framework/sdr/s2_diversity.h) | Cabecera freestanding (0 `#include`s libc) compartida entre `s2_sdr_daemon.c` y `test_s2_diversity.c`. Define `struct s2_diversity_ctx`, `struct s2_div_metrics`, gate fail-closed `s2_div_max_chains_for_device(is_g3)`, índices canónicos (`0=ANT2/0x04`, `1=ANT3/0x08`, `2=RX0/0x01`, `3=RX1/0x02`), puntuación RSSI pura y compuesta RSSI + H-sync (`s2_div_chain_score`, peso `25..100 %`), selección `s2_div_update()` con histéresis `+3 dB` por candidata (`pending_ant` anti-flap), cambio inmediato `+6 dB`, failover `+1.2 dB`, filtro mute (`< 500`), comprobación echo-ack `s2_div_scan_ack_matches()`, resolución segura de máscaras manuales/AUTO (`s2_div_manual_ant_mask()`), y marcadores explícitos `TODO(hw-verify)` y `TODO(mrc)`. | N3 (`is_g3 != 1`) queda fail-closed en `chain_count = 2` (`ANT2`/`ANT3`), nunca emite `0x01`/`0x02` y es equivalente paso-a-paso al algoritmo legacy. |
| [`framework/sdr/s2_sdr_daemon.c`](../../framework/sdr/s2_sdr_daemon.c) | Conserva `g_is_g3` desde `s2_buildprop_is_g3()` en `init_target_iq_window()`; inicializa `struct s2_diversity_ctx` con `s2_div_init(&div, g_is_g3)`; `diversity_probe()` sondea siempre `ANT2+ANT3` (`a2=0`) y, **solo en G3** (`div->chain_count > 2`), sondea además `RXDFE0+RXDFE1` (`a2=0x03`) exigiendo echo-ack en `res01[0] >> 16` para degradar limpiamente a 2 cadenas ante hooks AP antiguos sin duplicar RSSI; usa `s2_div_manual_ant_mask()` en el lazo de captura; registra telemetría `div.last_hsync[div.active_ant]`; actualiza etiquetas HUD (`AUTO4:A2/A3/R0/R1` en G3; `AUTO:A2/A3` intacto en N3). | En N3 (`g_is_g3 == 0`) nunca envía el 2º `CMD_SCAN_CH` ni cambia HUD ni máscaras. |
| [`framework/sdr/s2_ap_hook.c`](../../framework/sdr/s2_ap_hook.c) | En `CMD_SCAN_CH`, bajo `#ifdef TARGET_G3_1400`, acepta `ant_mask` de 4 bits opcional en `req->a2` (`0` → default `0x0c` para 100 % compatibilidad retroactiva; `0x03` → `RXDFE0+1`) y devuelve echo-ack `cur \| (ant_mask << 16)` en `res[0]` solo cuando `a2 != 0`. | Build N3 (sin `-DTARGET_G3_1400`) mantiene `ant_mask = 0x0cu` y `cur_word = cur`: **binario 100 % bit-a-bit idéntico**. |
| [`framework/sdr/s2_usb3_ctl.c`](../../framework/sdr/s2_usb3_ctl.c) | Añade argumento CLI opcional #5 `[ant_mask_hex]` al subcomando `scan` para facilitar prueba de banco `0x03` vs `0x0c` en G3 (sin argumento, `a2 = 0` y salida idéntica). | Retrocompatible 100 %. |
| *(nuevo)* [`framework/sdr/test_s2_diversity.c`](../../framework/sdr/test_s2_diversity.c) + [`framework/sdr/build.sh`](../../framework/sdr/build.sh) | Suite host exhaustiva (191 checks) + integración en `build.sh`: gate G3/N3/desconocido, **prueba de equivalencia lockstep contra la función legacy de 2 cadenas en N3** (incluyendo rechazo de `RX0/RX1` aunque tengan RSSI masivo o selección manual `3`/`4`), comparación de 4 cadenas RSSI, anti-flap con `pending_ant`, failover `+1.2 dB`, puntuación compuesta RSSI + H-sync (rechazo de interferente sin H-sync), echo-ack de hooks legacy, resiliencia a sondas parciales y seguridad contra overflow de 32 bits. | Demuestra explícitamente tanto 4CH en G3 como preservación 2CH en N3. |

---

## 3. Verificación (tests host, cross-compile aarch64/Cortex-M7 e higiene)

Todas las pruebas se ejecutaron offline (0 hardware físico), dejando artefactos temporales fuera del árbol git:

### 3.1 Tests host (`gcc 16.2.0`, `-Wall -Wextra -Werror`)

- `✅ Confirmado` `framework/sdr/test_s2_diversity.c`: **`191 checks, 0 failures (PASS)`** (incluye prueba lockstep de equivalencia N3 2 cadenas vs referencia legacy).
- `✅ Confirmado` `framework/sdr/test_s2_shareram.c` (`-DTARGET_G3_1400`): **`43 checks, 0 failures (PASS)`**.
- `✅ Confirmado` `framework/sdr/test_s2_shareram.c` (N3 default): **`43 checks, 0 failures (PASS)`**.
- `✅ Confirmado` `framework/sdr/test_fm_cvbs.c` + `fm_cvbs_demod.c`: **`ALL PASS`** (`TEST1` `25.15 dB` / `333.2 fps`, `TEST2` `22.20 dB`, `TEST3` `24.15 dB` / `625.9 fps`).
- `✅ Confirmado` `framework/sdr/test_dji_vop_display.c` + `dji_vop_display.c`: **`140 checks, 0 failures -> ALL PASS`**.

### 3.2 Cross-compile (NDK r25c `C:\Android\ndk\android-ndk-r25c`, `-Wall -Wextra -Werror`)

- `✅ Confirmado` **AArch64 freestanding `s2_sdr_daemon`** (`--target=aarch64-linux-android28 -mcpu=cortex-a53 -O3 -ffreestanding -nostdlib -static`): **`123,616 B`**, `ELF64 EXEC AArch64`, **0 warnings**, **0 símbolos indefinidos** (`llvm-nm -u`).
- `✅ Confirmado` **AArch64 freestanding `s2_usb3_ctl`** (`--target=aarch64-linux-android28 -mcpu=cortex-a53 -O2 -nostdlib -nostdinc -static`): **`21,856 B`**, `ELF64 EXEC AArch64`, **0 warnings**, **0 símbolos indefinidos**.
- `✅ Confirmado` **Cortex-M7 `s2_ap_hook.c` G3 (`--target=armv7em-none-eabi -mcpu=cortex-m7 -mthumb -Os -DTARGET_G3_1400`):** `s2_ap_hook_g3.bin` = **`5,103 B`**, entrada exacta `00051000 T wtfg3_omc_hook`, `__bss_start = 61180000`, `__bss_end = 61191004`, **0 warnings**.
- `✅ Confirmado` **Cortex-M7 `s2_ap_hook.c` N3 (sin `-DTARGET_G3_1400`):** `s2_ap_hook_n3.bin` = **`5,033 B`**, SHA-256 **`E8435DA2F166CBE9943F097699EC415F597256E1982A15FED24DBDFF28A464E0`** — **100 % bit-a-bit idéntico** al build base `840381a` antes de esta rama.

### 3.3 Higiene de repositorio

- `✅ Confirmado` `python framework/mods/tools-dev/check_repo.py tree`: `OK: repository policy (tree, max 5 MiB per file).`

---

## 4. Pendiente en hardware y trabajo futuro (`🟡` / `TODO`)

1. **`🟡` Verificación en G3 física (a cargo de Felipe):**
   - Cargar el nuevo `s2_ap_hook_g3.bin` y comparar con `s2_usb3_ctl scan <nf> 0x3c000 0x0c` (`ANT2+ANT3`) vs `s2_usb3_ctl scan <nf> 0x3c000 0x03` (`RX0+RX1`), confirmando que aparece `mask=0x00000003` y valores RMS coherentes en `rms2`/`rms3` (`word0=RX0`, `word1=RX1`).
   - Confirmar captura individual `CMD_IQ_CAPTURE` con `ant_mask=0x01` (`RX0`) y `ant_mask=0x02` (`RX1`) a `bw=4` (sin duplicado ZOH y con demodulación CVBS limpia) y observar conmutación `AUTO4:A2/A3/R0/R1` en el HUD del daemon al tapar antenas físicas.
2. **`TODO(mrc)` (iteración posterior, fuera de este paso):**
   - Combinación coherente MRC (p. ej. suma de productos conjugados en Cortex-M7 sobre `0x0c` y/o `0x03`, referencia conceptual `docs/temas/ANALG3N_ANALISIS_GEMINI.md:89,109`) en lugar de selección de 1 cadena.
3. **Opcional futuro (métrica H-sync en sonda):**
   - `s2_diversity.h` ya soporta `has_hsync = 1` (`s2_div_chain_score` probado en host). Cuando el hook AP o un blitz rápido en host reporte puntuación H-sync por cadena, `diversity_probe()` podrá activar `m.has_hsync = 1` sin cambiar el motor de selección.

---

## 5. Commits

| Hash | Asunto |
|---|---|
| `74d4ef3` | `docs(sdr): start QUADVERSITY_4CH_GEMINI log with 4-chain RE audit` |
| `9eac023` | `feat(sdr): add freestanding 2CH/4CH diversity controller (s2_diversity.h) and host tests` |
| `c9f5496` | `feat(sdr): integrate G3-only 4-chain diversity (AUTO 4CH) in daemon and AP hook` |
| *(este commit)* | `docs(sdr): finalize QUADVERSITY_4CH_GEMINI with verification results and commit log` |

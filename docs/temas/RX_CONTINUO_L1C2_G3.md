# Bitácora: parche L1C2 de RX continuo (rx_state==2) para G3 fw `01.00.1600`

- **Rama:** `worktree-agent-a08f863c34d82a924` (base `main` `ab9ed66`)
- **Fecha:** 2026-12-10
- **Alcance:** análisis + implementación, **sin hardware**, del parche L1C2 de
  recepción continua en el flujo de bringup propio (`framework/sdr/`), para
  eliminar la ventana de silencio del escaneo idle O4 y habilitar captura
  continua de vídeo analógico en la G3 (`e3t_zv902`, build `38460`).
- **Objetivo del frente:** la imagen analógica real ya se ve
  ([`ANALOG_RF_BRINGUP_G3_1600.md`](ANALOG_RF_BRINGUP_G3_1600.md)) pero
  entrecortada porque el hook solo mitiga el duty-cycle (~51 ms ON / 60 ms OFF)
  con una sonda `IQ_FLAG_WAIT_ACTIVE` de 1 ms; **no** aplica el bloqueo L1C2.
- **Convención:** ✅ confirmado (con ruta/offset) · 🟡 hipótesis/parcial · ❌ descartado.
- **Procedencia de la pista:** AnalG3N (`codeberg.org/yi5/AnalG3N`, autor
  `0x796935`, MIT) `sdr/s2_rf_switch.sh` — tratado como lead y **confirmado
  estructuralmente contra nuestro firmware stock** (ver §2). Igual criterio que
  la adopción de `IQ_DUMP_DST=0x73278000` con atribución.

---

## 1. Premisa y correcciones

El handoff pedía: verificar `0x7302a860 == 0xfaf1fbb2` y parchear 5 palabras
(`0x7302a710`, `0x7302a798`, `0x7302a79c`, `0x7302a860`, `0x7302a890`);
registros `L1C_RF_DWELL_MS=0x71248f48`, `L1C_RF_RX_STATE=0x71248f4c`.

Correcciones tras verificar la fuente y el firmware:

1. 🟡→✅ **El gate NO es una igualdad numérica** sino un **substring
   case-insensitive** de `faf1fbb2` en la salida de `dw 0x7302a860 1` (LK UART).
   Es exactamente el mismo estilo *fail-closed* que ya usa la ampliación de
   Banda 4 (`if "0a8009eb" in pre_l1c.lower()`), así que encaja sin fricción.
2. ✅ **`L1C_RF_DWELL_MS`/`L1C_RF_RX_STATE` (`0x71248f48/f4c`) NO intervienen en
   el parche.** No aparecen en `s2_rf_switch.sh`. El mecanismo de RX continuo es
   **únicamente** el parche de 5 palabras sobre el segmento L1C2 (código Thumb-2
   de la máquina de estados del escaneo idle), aplicado en LK antes de arrancar
   el AP, igual que la Banda 4. Esos dos registros son direcciones de RAM viva de
   L1C que el hook lee en otro contexto (vecindario `0x71248xxx`, junto a
   `L1C_RF_CUR_NF=0x71248f7c`), no parte del parche.

## 2. Confirmación contra el firmware stock (solo lectura)

Evidencia: `captures/full-dump-20261204-160932/vendor/modem_firmware/sparrow2/za530_pro/l1c.img`
(644,736 B, `IM*H` v2, `plain_checksum @0x98 = 0x4e891ef0` ✅ = referencia za530_pro).

- ✅ **`0x7302a860` cae dentro del segmento `L1C2` del contenedor `IM*H`.** La
  tabla de secciones del header tiene dos bloques:
  - `BLLK` → load `0x71000000`, size `0x4ca80` (código/datos L1C principal; aquí
    viven los offsets de Banda 4 `0x71047xxx`/`0x71049xxx`).
  - `L1C2` → load **`0x73018000`**, size **`0x50978`**, cubre
    **`0x73018000 .. 0x73068978`**.
  Las 5 direcciones del parche están **todas en rango** (block-offsets
  `0x12710`, `0x12798`, `0x1279c`, `0x12860`, `0x12890`, todos `< 0x50978`).
  Evidencia: parseo del header (tags `BLLK`/`L1C2` en `0xc0`/`0xe0`; load addr en
  `0xd0`/`0xf0`).
- 🟡 **La palabra `0xfaf1fbb2` NO es visible estáticamente en `l1c.img`.** El
  payload está **cifrado (TBIE)**: markers `PRAK`/`TBIE` en el header (`0x2c`),
  entropía del payload = **8.00 bits/byte** (cifrado total). **Lo mismo ocurre
  con la palabra-gate de Banda 4 (`0x0a8009eb`), que tampoco aparece en el
  archivo cifrado y sin embargo el gate funciona en vivo.** Conclusión: ambas
  palabras-gate solo existen en la **RAM descifrada** tras cargar la imagen; el
  gate se verifica en el bringup con `dw`, no sobre el archivo. No se puede (ni
  es necesario) confirmar `0xfaf1fbb2` offline sin descifrar TBIE.
- ✅ **Los 5 valores decodifican como Thumb-2 coherente con "rx_state=2".**
  `0x7302a710 = 0x0a02f04f` y `0x7302a860 = 0x0a02f04f` → `f04f 0a02` =
  **`MOV.W r10, #2`** (fuerza el registro de estado a 2). Las otras 3 palabras
  parchean instrucciones adyacentes de la misma máquina de estados. Internamente
  consistente con "bloquear el idle scan en rx_state==2 al 100%".

Valores a escribir (confirmados verbatim de la fuente MIT y verificados en rango):

| Dirección | Valor (u32 LE) | Decodificación |
|---|---|---|
| `0x7302a710` | `0x0a02f04f` | `MOV.W r10,#2` |
| `0x7302a798` | `0xf04f1012` | parche parcial |
| `0x7302a79c` | `0x98260a02` | completa `MOV.W r10,#2` + sig. |
| `0x7302a860` | `0x0a02f04f` | `MOV.W r10,#2` (sobrescribe la palabra-gate) |
| `0x7302a890` | `0xd10fa00e` | parche de salto |

## 3. Implementación (acotada a G3; N3 idéntico)

- ✅ `framework/sdr/s2_ap_bringup.py`:
  - Nuevo spec `l1c2_rxcont_{check,expected,patches}` **solo en el perfil
    `e3t_zv902`**; `e3t_zv300` (N3) lleva `l1c2_rxcont_patches: []` → el bloque
    se omite y la ruta N3 queda idéntica al upstream.
  - Nuevo helper puro `l1c2_patch_gate(expected, dw_output)` (substring
    case-insensitive, fail-closed) — testeable sin ADB.
  - Nuevo flag CLI `--no-continuous-rx` (por defecto **activado**).
  - En `main()`, tras la ampliación de Banda 4 y antes del disparo de arranque
    del AP (`0x6110bcca..`), bloque gate+parche L1C2 que imita 1:1 el de Banda 4:
    lee `dw 0x7302a860 1`, si el gate pasa escribe las 5 palabras; si no, imprime
    `L1C2 ... mismatch (skipping continuous-RX lock ...)` y **sigue sin parchear**
    (comportamiento actual, captura por duty-cycle).
- ✅ `framework/sdr/Invoke-AnalogRfG3.ps1`:
  - Nuevo parámetro `[bool]$ContinuousRx = $true`; añade `--no-continuous-rx` al
    invocar el bringup cuando se pasa `-ContinuousRx:$false`.
  - Detección de líneas: `Say` cuando el lock se aplica; `Warn` cuando se omite.
- ❌ **No** se tocó `s2_ap_hook.c` (el mecanismo es puro parche de imagen en LK;
  el hook no interviene) ni `dji_vop_display.{c,h}`.

### Secundario (3) — diagnóstico de estándar y forzado NTSC/PAL (bajo riesgo, con test)

- ✅ `s2_sdr_daemon.c` `write_analog_status()`: ahora publica
  `detected_std` (NTSC/PAL), `force_std` (auto/ntsc/pal), `hsync` y `vsync`
  (antes solo en el HUD del canvas) para diagnosticar desde el PC.
- ✅ Forzar estándar: nuevo comando de daemon `set-std auto|ntsc|pal` (en
  `analog.cmd`) + global `g_force_std` reaplicado en cada (re)init del demod.
  ✅ **Hallazgo:** poner solo `force_std` NO bastaba — el bloque de autodetección
  (que es el único que fija `detected_std`/`nom_line_samples`/`out_h`) se **salta**
  cuando `force_std != AUTO`, así que forzar PAL dejaba el *timing* en NTSC. Se
  añadió el helper `fm_cvbs_set_std()` (en `fm_cvbs_demod.{c,h}`) que aplica el
  mismo *timing* que la autodetección (fail-safe: AUTO no toca el *timing*).
- ✅ `Invoke-AnalogRfG3.ps1`: parámetro `[ValidateSet('auto','ntsc','pal')]$Std`
  (por defecto `auto`); la fase `tune` envía `set-std $Std`. `analog.status`
  mostrará `detected_std`/`force_std`/`hsync`/`vsync`.
- ✅ Parser `cvbs_std_from_name` libc-free (freestanding), exacto (no prefijo),
  case-insensitive, NULL/desconocido → AUTO.

## 4. Pruebas host (cifras reales, 2026-12-10)

- ✅ `s2_ap_bringup.py --selftest` → **PASS (9/9 cases)** (Windows Python 3 y
  WSL): se añadió el caso 9 del gate L1C2 (substring fail-closed + tabla G3 /
  N3 vacía). `s2_profile_preflight.py --selftest` → **PASS** (sin regresión).
- ✅ `test_fm_cvbs` (gcc 15.2.0 WSL, `-O3 -Wall -Wextra`) → **ALL PASS**:
  TEST1 NTSC 25 dB PSNR 25.15 dB (324 fps), TEST2 22.20 dB, TEST3 24.15 dB,
  **TEST18 std knob (parse/name/force) PASS** (nuevo: parser, nombres y que
  `fm_cvbs_set_std(PAL)` fija `detected_std=PAL`, `out_h=288`, línea más larga).
- ✅ Cross-compile aarch64 del daemon con el patrón de `build.sh`
  (`clang --target=aarch64-linux-gnu -mcpu=cortex-a53 -O3 -Wall -Wextra
  -ffreestanding -nostdlib -static`, NDK r25c) → **exit 0, 0 warnings**,
  `s2_sdr_daemon` 134,536 B (vs 132,640 B base; +1.9 KB por las líneas de
  estado y el knob). Verifica que las nuevas APIs del demod enlazan sin libc.
- 🟡 El efecto real (imagen fluida, fps, NTSC/PAL correcto) solo se puede
  medir en las gafas (ver §6). Nada se ejecutó contra hardware.

## 5. Fail-closed (resumen)

- No se parchea si `dw 0x7302a860 1` no contiene `faf1fbb2` (gate idéntico a
  Banda 4). Se registra y se continúa sin el parche (captura por duty-cycle).
- El perfil N3 no define el parche → nunca se aplica fuera de G3.
- El flag `--no-continuous-rx` permite desactivarlo explícitamente.
- Es RAM 100% volátil: apagar y encender restaura el firmware stock.

### 5bis. Diagnóstico de estándar (secundario)

- `detected_std`/`force_std`/`hsync`/`vsync` son **solo lectura/diagnóstico** en
  `analog.status`; `set-std auto` mantiene el comportamiento actual (autodetección).
- `fm_cvbs_set_std(AUTO)` no cambia el *timing* → sin regresión para el flujo AUTO.
- N3 no se ve afectado (el knob es del daemon común; AUTO = comportamiento previo
  y `test_dji_vop_display`/ruta N3 no se tocaron).

## 6. Prueba corta en gafas (para el humano)

Secuencia con el harness (el dueño la ejecuta; el agente no toca hardware):

1. `& $rf -Phase bringup -Yes` (con `pigeon_current_type=za530_pro`). Esperado en
   el log, además de las líneas de Banda 4:
   `L1C2 continuous RX lock applied (rx_state=2, 100% 5.8 GHz RX; no scan mute window)`.
   Si saliera `L1C2 0x7302a860 mismatch (skipping continuous-RX lock ...)`, el
   bringup sigue (sin el parche) y hay que anotar la palabra leída.
2. `& $rf -Phase start`, `& $rf -Phase tune -Freq 5880 -Band R -Ch 7 -Antenna 1`,
   `& $rf -Phase show`. Esperado: respecto a la prueba previa sin el parche,
   `analog.status` con **`frames` subiendo mucho más rápido** y la imagen
   **fluida** (referencia AnalG3N: 44–52 fps) en vez de entrecortada.
3. Para contrastar A/B: repetir el bringup con
   `& $rf -Phase bringup -Yes -ContinuousRx:$false` (captura por duty-cycle) y
   comparar `frames`/fluidez.
4. Si la imagen parece "de otro canal" (NTSC/PAL inestable), fijar el estándar:
   `& $rf -Phase tune -Freq 5880 -Band R -Ch 7 -Antenna 1 -Std ntsc` (o `pal`).
   Comprobar en `& $rf -Phase status` que `analog.status` trae `detected_std=`,
   `force_std=`, `hsync=`, `vsync=` y que `force_std` refleja lo pedido.

## Commits

| Hash | Asunto |
|---|---|
| `2a1c108` | `docs(sdr): abrir bitacora RX_CONTINUO_L1C2_G3 + confirmacion firmware` |
| `812b208` | `feat(sdr): L1C2 continuous-RX lock (rx_state==2) en s2_ap_bringup, fail-closed` |
| `e2113b5` | `feat(sdr): -ContinuousRx (por defecto on) en Invoke-AnalogRfG3 bringup` |
| `e24ab68` | `feat(sdr): detected_std/force_std/hsync/vsync en analog.status + set-std NTSC/PAL` |
| `2247458` | `feat(sdr): -Std auto|ntsc|pal en Invoke-AnalogRfG3 (fase tune)` |
| *(este)* | `docs(sdr): cerrar bitacora RX_CONTINUO_L1C2_G3 (tests host, secundario)` |

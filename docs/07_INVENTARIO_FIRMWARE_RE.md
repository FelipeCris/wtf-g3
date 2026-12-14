# 07 — Inventario de firmware y nivel de ingeniería inversa (G3)

> **Alcance:** DJI Goggles 3 `e3t_zv902` (Exynos 9810 host + módem **Sparrow2**),
> firmware `01.00.1600` / build `38460`. Matriz de **qué artefactos de firmware
> tenemos**, **de cuáles se ha hecho RE**, y **a qué nivel**.
>
> **Convención de certeza:** `✅ Confirmado` (con ruta/offset/hash) · `🟡 Hipótesis/Parcial`
> · `❌ Descartado / no disponible`. **Nivel de análisis:** ❌ ninguno · 🟡 parcial · ✅ profundo.
>
> **Regla de evidencia (repo):** aquí van **solo rutas relativas, hashes y manifiestos**;
> **NUNCA bytes de firmware** (política de `AGENTS.md`). Las imágenes/volcados viven en
> carpetas **ignoradas** (`captures/`, `snapshots/`) o inmutables (`My Backup/`,
> `snapshots/baseline-20261124/`).

---

## Propósito

Responder de un vistazo: **"¿este archivo de firmware lo tenemos? ¿descifrado? ¿reversado?
¿hasta dónde?"** — antes de asumir que "falta un archivo" o de re‑derivar un análisis ya
hecho. Es la referencia que `AGENTS.md` manda consultar primero. Complementa (no duplica):

- [`05_PAYLOADS_Y_ARTEFACTOS.md`](05_PAYLOADS_Y_ARTEFACTOS.md) — payloads/comandos/claves de protocolo.
- [`06_INVENTARIO_FUENTES.md`](06_INVENTARIO_FUENTES.md) — mapa de carpetas del repo.
- [`02_CONOCIMIENTO_CONFIRMADO.md`](02_CONOCIMIENTO_CONFIRMADO.md) — verdad técnica consolidada.
- [`temas/RECOVERY_INVENTORY.md`](temas/RECOVERY_INVENTORY.md) — recuperación por partición eMMC.

## Cómo usar / mantener

1. **Antes de pedir/buscar un artefacto:** localízalo en la matriz. Si la fila dice que ya
   está (local/ignorado), úsalo desde `captures/`/`snapshots/`; no re‑captures.
2. **Al obtener/descifrar/analizar firmware nuevo:** añade o actualiza la fila (ruta,
   formato, estado de cifrado, herramientas, nivel, hash del `SHA256SUMS`/manifiesto, doc de
   referencia). Mantén la sección **"Qué NO tenemos / huecos"** al día.
3. **Hashes:** cita el `SHA256SUMS`/`*_manifest.json` que ya existe; no pegues el binario.
4. Esta tabla **no decide** rumbo técnico: para eso están los `temas/*` citados en cada fila.

---

## Matriz principal

Leyenda de columnas: **Componente** · **Archivo(s) + ruta** (ignorado salvo nota) ·
**Formato** · **Cifrado / plaintext** · **RE hecha (herramientas)** · **Nivel** · **Doc(s)** · **Hash**.

### A. Módem Sparrow2 — firmware STOCK de DJI (por dron y por build)

Un solo chip Sparrow2; el firmware se **recarga por perfil de dron** (`pigeon_current_type`)
desde `/vendor/modem_firmware/sparrow2/<perfil>/`. Perfiles presentes: `za530_pro` (O4 Pro, por
defecto), `za530_lite`, `wa140` (Mini 4 Pro), `wm1695` (O3), `wa020`, `wa030`, `wa233`, `wa520`,
`wa521`, `wa530`, `universal`. **Todas las `.img` de código son contenedores `IM*H` v2 `PRAK`
(firma RSA‑3072) + `TBIE` (cifrado, clave en OTP del chip).** Solo la **cabecera** es legible.

| Componente | Archivo(s) + ruta | Formato | Cifrado / plaintext | RE hecha (herramientas) | Nivel | Doc(s) | Hash |
|---|---|---|---|---|---|---|---|
| **bootarea** (LK / `modem-pub_key`) | `…/sparrow2/bootarea.img` (en baseline/vendor img) | `IM*H` v2, preámbulo 0x400 + contenedor `module_id="bootloader"` | Cifrado TBIE; **plaintext del LK volcado** (`lk_bllk@0x61100000`, `lk_blfa@0x57000`) | ✅ Ghidra/capstone Thumb‑2: función de auth `0x6110b0??–0x6110b210` localizada (firma RSA `bl 0x6110acd0`, checksum `bl 0x6110c110`); `framework/sdr/lk_find_auth.py` | ✅ profundo (rutina de verificación mapeada) | `temas/LK_VERIFY_BYPASS.md`, `temas/LK_BYPASS_PATCH.md`, `temas/STOCK_MODEM_FW_RE.md` §1 | LK plaintext en `captures/sparrow2-plain-stock-20261210-222917/` (87088 B); `cksum_plain=0xddaf6766` |
| **scp** (system/secure ctrl) | `…/sparrow2/<perfil>/scp.img` | `IM*H` v2, `module_type=TSCP`, carga `BLM0@0x62000000` | Cifrado TBIE; **plaintext NO volcado** (core aparte, no direccionable por LK hexdump) | ❌ (solo cabecera) | ❌ ninguno | `temas/STOCK_MODEM_FW_RE.md` §2 | `scripts/sparrow2_fw_manifest.json` |
| **ap** (Cortex‑M7, AP) | `…/sparrow2/<perfil>/ap.img` | `IM*H` v2, `BLLK@0x400`, ITCM `0x51000`, RAM `0x61180000` | Cifrado TBIE; **plaintext volcado** (válido: tabla de vectores M7, SP `0x2006e500`) | ✅ ISA = Thumb‑2 (confirmada por el hook vivo); IPC al DSP (`DA_AP_2_DSP`, `da_dsp_ipcrecv`) identificado | 🟡 parcial (estructura + IPC; no RE funcional completa) | `temas/STOCK_MODEM_FW_RE.md` §2, `temas/DSP_ISA_RE.md` H2/H4 | `captures/sparrow2-plain-stock-20261211-083556/ap.bin`; `cksum_plain=0xbc2e9631` (za530_pro 1600) |
| **cp** (control "pigeon", M7) | `…/sparrow2/<perfil>/cp.img` | `IM*H` v2, `BLLK@0x70000000` + `CP2@0x733ca000` | Cifrado TBIE; **plaintext volcado** (SP `0x200682f0`, vectores M7) | ✅ ISA = ARM Cortex‑M (confirmada por volcado) | 🟡 parcial | `temas/DSP_ISA_RE.md` H2 | `scripts/sparrow2_fw_manifest.json` |
| **l1c** (PHY/link, M7) | `…/sparrow2/<perfil>/l1c.img` | `IM*H` v2, `BLLK@0x71000000` + `L1C2@0x73018000` (+`L1C3@0x731d8000` en `universal`) | Cifrado TBIE; **plaintext volcado** (SP `0x2008c478`, vectores M7) | ✅ ISA = ARM Cortex‑M; parches Band‑4 `0x71047xxx` y RX continuo `0x7302axxx` localizados en segmentos | 🟡 parcial (puntos de parche, no RE total) | `temas/STOCK_MODEM_FW_RE.md` §2, `temas/DSP_ISA_RE.md` H2 | `cksum_plain=0x4e891ef0` (za530_pro 1600); por dron en `temas/SPARROW2_FW_FINGERPRINTS.md` |
| **dsp** (CEVA VLIW, OcuSync baseband) | `…/sparrow2/<perfil>/dsp.img` | `IM*H` v2, `BLLK@0x73200000` (copy‑table interna, código empieza en `0x28`/PC `0x20e34`) | Cifrado TBIE; **plaintext REAL volcado** vía freeze‑trick (`dsp_plain_real.bin`, 255040 B) | ✅ ISA = **CEVA‑X / XC (perfil activo CEVA‑XC4500; antes X1622)**; **TRACE32 ISS arranca y EJECUTA offline** (byte‑swap 16 b), desensamblado **operando‑preciso** que valida la tabla seewa `ceva_disasm.py`/`ceva_asm.py`; **mapa RX reconstruido** (`region_map.py`/`rx_map.py`: código `0x0–0x2c000`, coef `0x32000–0x36000`, picos MAC `0x25000`); **kernel MRC propio validado en el ISS** | 🟡 parcial (estructura, ISA, mapa RX y aritmética MAC/MRC resueltos; reconstrucción completa de la cadena FM/CVBS del tercero NO cerrada) | `temas/DSP_RX_RECON.md`, `temas/DSP_RX_DISASM.md`, `temas/DSP_CEVA_TRACE32_SIM.md`, `temas/DSP_CEVA_PSEUDOCODE.md`, `temas/DSP_CEVA_AUTHORING.md`, `temas/DSP_ISA_RE.md`, `temas/DSP_CEVA_TOOLKIT.md` | `dsp_plain_real.bin` sha256 `f38f2329…fb1a6a` (NO al repo); `cksum_plain` por dron en `temas/SPARROW2_FW_FINGERPRINTS.md` |
| **NVRAM / tablas SDRH** | `rf_nvram/cp_nvram/pwr/ipc/amt/share_info.bin` (`…/sparrow2/…` y `/cali/sdr/nvram/`) | Contenedor **`SDRH`** (magic `53 44 52 48`) | **EN CLARO** (entropía 0,4–2,8) | ✅ decodificables; `rf_nvram/cp_nvram/share_info` byte‑idénticos entre drones; `pwr/ipc` difieren | 🟡 parcial (estructura leída; sin tokens de "modo analógico") | `temas/STOCK_MODEM_FW_RE.md` §1/§3 | `scripts/sparrow2_fw_manifest.json` |

> **Fuentes del plaintext stock:** volcados en RAM por el **freeze‑trick / bypass #2** (la LK
> descifra en el die; se lee la RAM antes de que el core pise el buffer). Carpetas ignoradas
> `captures/sparrow2-plain-stock-*`, `captures/dsp-plain-*-predsp/`, `captures/dsp-plain-oracle/<sha>/`.
> Copia byte‑idéntica del `dsp.img` del dispositivo en `captures/framework-V2/system/vendor/modem_firmware/sparrow2/`
> (sha `aa2d3781…c0301a56`, confirmado contra el equipo).
>
> **Firmware stock del módem que TENEMOS (cifrado, cabecera legible) — todos los perfiles de dron
> y varios builds:** `captures/full-dump-20261204-160932/.../modem_firmware/sparrow2/` y
> `captures/scratch/vendorscan/{baseline_vendor,baseline_vendor2,ota1300,ota1400}/…/sparrow2/`
> (11 perfiles × `ap/cp/dsp/l1c/scp` + nvram). Metadatos/hashes en `scripts/sparrow2_fw_manifest.json`.
> **DSP descifrado (plaintext) de perfiles de OTROS drones vía oráculo del chip:**
> `captures/dsp-plain-{wa140,wa233,wa520,wa521,wm1695,wa520x1400}-predsp/dsp.bin` y el barrido
> exhaustivo `captures/dsp-plain-oracle/<sha>/` (40/40 contenidos únicos descifrados). Son código
> CEVA verificado (no IQ). Ver `temas/DSP_ISA_RE.md` H13‑H14.

### B. Stack ALT del tercero (vídeo analógico FM, build DJI 2024‑12‑11)

Cuatro imágenes que el framework de terceros carga en RAM para activar CVBS. Capturadas en claro
de `/tmp/g3-analog-the third-party framework/session/` durante una sesión. **Son el perfil `za530_pro` 2024‑12‑11**;
`ap/cp/l1c` = stock de esa época (OTA 1300); **solo el `dsp` está modificado** (+122 KB).

| Componente | Archivo(s) + ruta | Formato | Cifrado / plaintext | RE hecha (herramientas) | Nivel | Doc(s) | Hash (`SHA256SUMS`) |
|---|---|---|---|---|---|---|---|
| **ap (alt)** | `captures/thirdparty-modem-imgs-20241211/ap.img` | `IM*H` v2 PRAK/TBIE | Cifrado; plaintext volcado (bypass #2) | ✅ = stock 1300 verbatim (ciphertext‑diff 99,43%; parche mínimo en `~0x65c`) | 🟡 parcial | `temas/ALT_MODEM_BRINGUP.md`, `temas/SEALED_OBJECT_RE.md` | `6fa654a7…4072` |
| **cp (alt)** | `…/thirdparty-modem-imgs-20241211/cp.img` | `IM*H` v2 PRAK/TBIE | Cifrado; plaintext volcado | ✅ = stock 1300 za530_pro (`cksum_plain` igual) | 🟡 parcial | idem | `3b3820e9…5f74` |
| **l1c (alt)** | `…/thirdparty-modem-imgs-20241211/l1c.img` | `IM*H` v2 PRAK/TBIE | Cifrado; plaintext volcado | ✅ = stock 1300 za530_pro | 🟡 parcial | idem | `075c8972…ac83` |
| **dsp (alt) — MODIFICADO** | `…/thirdparty-modem-imgs-20241211/dsp.img` (368064 B, +122 KB vs stock) | `IM*H` v2 PRAK/TBIE; IV = stock OTA‑1300 za530_pro | Cifrado (entropía cola 8,0); **plaintext volcado y verificado** (2 dumps 99,76% idénticos) | ✅ composición resuelta: base stock za530_pro‑1300 (69,7% verbatim) + injerto DJI (código de `wa520` relocalizado, delta +133472) + ~19 KB VLIW NOP‑pesado (autoría tercero) + tablas; LUT de 449 int16 en `~0x52000`. ISA CEVA‑XC (`ceva_disasm.py`) | 🟡 parcial (estructura y origen resueltos; demod a nivel de instrucción NO reconstruido — VLIW sin toolchain público) | `temas/DSP_ISA_RE.md` H10‑H16, `temas/SEALED_OBJECT_RE.md` | `1e985cf9…5607` |

### C. Objeto sellado del plugin analog‑video

| Componente | Archivo + ruta | Formato | Cifrado / plaintext | RE hecha | Nivel | Doc(s) | Hash |
|---|---|---|---|---|---|---|---|
| **Región sellada** | `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/lib/plugins/analog-video/libanalog_loader.so`, offsets `0xc400–0x1bbe38` (1,69 MiB) | Blob ChaCha20 del tercero (dentro de un ELF aarch64) | **Cifrado E2E** (entropía 8,000; sin magics `IM*H`) | ✅ análisis estructural + strings fuera de la región (`sealed patch`, `UART path`); 🟡 se infiere que contiene las 4 imágenes alt (suma ≈ 1,75 MB) + parche LK | 🟡 parcial (no se descifra; ya no es el blanco: el bringup lee las `.img` de `/vendor`) | `temas/SEALED_OBJECT_RE.md`, `temas/LK_VERIFY_BYPASS.md` H3/H4 | ELF sha256 `30f98e16…` |

### D. Plugins de the third-party framework (lado Android/A53, ELF aarch64)

| Componente | Archivo(s) + ruta | Formato | Cifrado / plaintext | RE hecha (herramientas) | Nivel | Doc(s) |
|---|---|---|---|---|---|---|
| **`libgoggles_ui.so`** | `…/full-dump-20261204-160932/.../the third-party framework/lib/plugins/goggles-ui/` | ELF ARM64, **no cifrado** | En claro | ✅ Ghidra: ~60 cmds, hooks GOT a Embedded Wizard, API `the third-party framework_gui_native_menu_register_v1` | ✅ profundo | `temas/RE_PLUGIN_GOGGLES_UI.md` |
| **`libfont_engine.so`** | `…/the third-party framework/lib/plugins/font-engine/` | ELF ARM64, en claro | En claro | ✅ Ghidra: 16 cmds, atlas `DONF`, hooks GOT render | ✅ profundo | `temas/RE_PLUGIN_FONT_ENGINE.md` |
| **`libanalog_video.so` / `libanalog_loader.so` / `the third-party framework-analog-host`** | `…/the third-party framework/lib/plugins/analog-video/`, `…/the third-party framework/libexec/` | ELF ARM64, en claro (salvo región sellada de loader) | En claro (loader: stripped) | ✅ Ghidra: doble rol, thunks `av_runtime_*`, despacho `the third-party framework-analog-host` | ✅ profundo (host) / 🟡 parcial (loader sellado) | `temas/RE_PLUGIN_ANALOG_VIDEO.md`, `temas/ALT_MODEM_BRINGUP.md` |
| **core/standard/bulk/log‑tcp (pluginloaderd, ABI)** | `…/the third-party framework/lib/plugins/…`, `…/the third-party framework/bin/pluginloaderd` | ELF ARM64, en claro | En claro | ✅ Ghidra: dispatcher NDJSON, 37 verbos, firma ELF = ABI (no cripto) | ✅ profundo | `temas/RE_PLUGINLOADERD_DISPATCHER.md`, `temas/RE_ELF_SIGNATURE_FIRMA.md`, `temas/THIRD-PARTY_PLUGINS_ARQUITECTURA.md` |

### E. Firmware oficial DJI — contenedores `IM*H` v2 (OTA / eMMC)

| Componente | Archivo(s) + ruta | Formato | Cifrado / plaintext | RE hecha | Nivel | Doc(s) |
|---|---|---|---|---|---|---|
| **OTA `0900`/`1000`/`1300`/`1400`** | `REA-QWEN/work/ota_rootfs/01.00.{0900,1000,1300,1400}/` (rootfs reconstruido) | ZIP OTA Android `BLOCK` + 3 `IM*H` anidados (`normal/scp/tos`) | **OTA en CLARO** (`enc_id=""`); `normal/scp/tos` internos siguen PRAK/TBIE | ✅ decodificado byte a byte; `system/vendor` extraídos; `sparrow2_imh_inspect.py` | ✅ profundo (contenedor) | `02_CONOCIMIENTO_CONFIRMADO.md`, `temas/STOCK_MODEM_FW_RE.md`, `temas/OTA_ROOTFS_COMPARISON.md` |
| **OTA `1500`/`1600`** | (paquete oficial) | `IM*H` v2 **`UFIE`** (`auth_alg=0x00040003`) | **Cifrado UFIE** (entropía ~7,9998) — sin claves | ❌ (solo cabecera) | ❌ ninguno | `02_CONOCIMIENTO_CONFIRMADO.md` |
| **eMMC `normal`/`scp`/`tos` (slots A/B)** | `snapshots/baseline-20261124/raw_partitions/{normal,scp,tos}{,_2}.img` (inmutable) | `IM*H` v2 PRAK/TBIE (`enc=4`) | **Cifrado** — sin claves | ❌ | ❌ ninguno | `temas/RECOVERY_INVENTORY.md` §2.2 |
| **eMMC en claro** (`system/vendor/blackbox/data/cache/cali/factory/…`) | `snapshots/baseline-20261124/raw_partitions/*.img` (26/26, 7,29 GiB, inmutable) | ext4/exFAT, **sin cifrar** (`ro.crypto.state=unsupported`) | En claro | ✅ montables/extraíbles; 2642 archivos + raw | ✅ profundo | `temas/RECOVERY_INVENTORY.md` |

### F. Claves / raíz de confianza — estado

| Ítem | Qué es | Estado | Doc(s) |
|---|---|---|---|
| **Clave TBIE (OTP del Sparrow2)** | Clave de cifrado del payload `IM*H` del módem, fijada en OTP del die | ❌ **NO disponible; nadie la tiene.** El chip descifra en silicio; el AP nunca ve texto plano salvo por el freeze‑trick. Reflashear OTP = brick | `temas/SEALED_OBJECT_RE.md`, memoria `tbie-otp-callejon-y-brick` |
| **Firma PRAK (RSA‑3072)** | Firma de cabecera+payload del módem | ❌ no falsificable; se **neutraliza en RAM** (bypass #2: `mb 0x6110b1b9 0xe7` + `mb 0x6110b200 0x04`/`0x6110b201 0xe0`) | `temas/LK_VERIFY_BYPASS.md`, `temas/DSP_FIRMWARE_FORGE.md` |
| **Keystream TBIE (dsp za530_pro)** | `stock_cipher XOR dsp_plain_real` | ✅ recuperado (entropía 7,999), válido en todo el payload salvo 130 B; habilita **forjar** un `dsp.img` propio sin la clave | `temas/DSP_FIRMWARE_FORGE.md` (breakthrough 2026‑12‑14) |
| **Clave LOGH `.enc`** | AES‑256‑CBC de logs; clave derivada en TEE | 🟡 motor identificado; captura de clave/IV de runtime pendiente (hardware) | `temas/LOGH_ENC_PROVENIENCE_AND_INVENTORY.md` |
| **Sobre `VARTD001` / TEE (`/dev/tee0`)** | Canal de instalación sellada de the third-party framework | 🟡 estructura documentada; interno del TEE sin abrir (fuera de alcance) | `temas/RE_INSTALADOR_SELLADO.md` |

---

## Herramientas de RE y manifiestos (sin firmware embebido)

- `scripts/sparrow2_imh_inspect.py` — decodificador de cabecera `IM*H`/`SDRH` (`--selftest`).
- `scripts/sparrow2_fw_manifest.json` — 55 imágenes stock (11 drones × 5 `.img`): `cksum_plain`,
  `date_bcd`, `size`, `sha256`. **Solo metadatos.**
- `framework/sdr/dsp_re/ceva_disasm.py` / `ceva_asm.py` — desensamblador/ensamblador CEVA‑X/XC por
  tabla (seewa‑eks `insn_16`); `forge_dsp_img.py` — empaquetador `IM*H` modificado; `verify_forge_pipeline.py`.
- `framework/sdr/lk_find_auth.py`, `sparrow2_lk_dump.py`, `dsp_re/{recon_map,diff_recon,xor_recon}.py`.
- **Toolkit CEVA** (manuales + tablas, NO firmware DJI): `captures/sparrow2-ceva-tools-20261212/`,
  `captures/sparrow2-ceva-trace32-20261212/` (ver sus `SHA256SUMS.txt`; incluye `X1622.pdf`,
  tablas `seewa-eks/insn_decoding/`, `NXP_SPF2`, `NuttX/arch/ceva/xc5`).
- Hashes del stack alt: `captures/thirdparty-modem-imgs-20241211/SHA256SUMS`;
  del stock 1300: `captures/scratch/stock1300/SHA256SUMS`.

---

## Qué NO tenemos / huecos (para responder rápido "¿lo tenemos?")

- ❌ **Clave TBIE del módem (OTP)** y **clave PRAK**: no recuperables; vía de silicio. Se trabaja
  **alrededor** (freeze‑trick para plaintext, keystream para forjar, bypass de firma en RAM).
- 🟡 **Reconstrucción completa del demod FM/CVBS del DSP del tercero:** NO cerrada. El ISA, el
  desensamblado operando‑preciso (TRACE32 ISS **sí ejecuta**), el ensamblado (`ceva_asm.py`), el mapa
  RX y el kernel MRC propio **ya se resolvieron**; lo que queda abierto es seguir toda la cadena FM→CVBS
  del tercero instrucción a instrucción (glue hand‑asm disperso + injerto RTK de DJI). No hay
  compilador C→CEVA público, así que se **autora** el kernel propio, no se recompila el de DJI.
- ❌ **OTA `01.00.1500`/`1600` (UFIE)** y particiones eMMC **`normal`/`scp`/`tos`**: cifradas, sin claves.
- ❌ **`scp.img` del módem descifrado:** core aparte, no direccionable por la consola LK; sin plaintext.
- ❌ **Contenido del objeto sellado (ChaCha20) del tercero:** no descifrado (y ya no es necesario: el
  bringup usa las `.img` de `/vendor`).
- ❌ **Rootfs `/` (~10 MB)** y **microSD exFAT (~40 GB)**: no volcados (ver `RECOVERY_INVENTORY.md` §4).
- ❌ **Paquete DJI de origen exacto** del `dsp` alt del tercero (variante +122 KB): no localizado en
  firmware de fábrica; hipótesis = injerto sobre za530_pro‑1300 + autoría propia (resuelto como
  composición, no como archivo único de DJI).
- 🟡 **Keystream de la cola (+122 KB)** del dsp alt: parcialmente; se completaría por oráculo.
- 🟡 **Logs `.enc` LOGH** y **TEE `VARTD001`**: pendientes de captura/apertura (hardware/alcance).

---

## Apéndice — Otras plataformas (fuera de G3/Sparrow2)

Dispositivos distintos de la G3 que aparecen en el repo. **Distinción importante:** los árboles
`captures/framework-V2/`, `captures/clean-v2-20261212/`, `captures/v2-*` y `captures/ghidra-v2-*`
**NO** son otra plataforma: son la **versión 2 del framework de terceros instalada sobre la MISMA G3**
(`e3t_zv902`, build `38460`) y un volcado completo de una **2ª unidad G3** (ver
[`temas/SESION_ADB_FRAMEWORK_V2_20261211.md`](temas/SESION_ADB_FRAMEWORK_V2_20261211.md),
[`temas/V2_ANALOG_DSP.md`](temas/V2_ANALOG_DSP.md)). Van clasificados como G3 arriba. Lo que sí es de
otro hardware:

| Plataforma / artefacto | Qué tenemos + ruta | Formato | Cifrado / plaintext | RE hecha (herramientas) | Nivel | Doc(s) | Hash |
|---|---|---|---|---|---|---|---|
| **DJI FPV Goggles V2** (FGDB28, codename gl170/gp150, SoC P1 "Pigeon") | **Hardware físico** (par bueno de Felipe) + **reconocimiento de escritorio**. **NO hay volcado/firmware en `captures/`.** | — (plataforma Leadcore/P1, no Exynos ni Sparrow2) | n/a (sin dump) | 🟡 solo recon de fuentes públicas (plataforma, ecosistema `fpv-wtf` margerine/wtfos/butter, gates de FW ≤0608); **sin RE propia de firmware** | ❌ ninguno (de firmware) | `temas/V2_RECON.md`, `temas/EXTENSION_O4_V2.md` | — |
| **DJI Goggles N3** (sibling de la G3) | **Fotos de teardown** (placas) en el pack CEVA; tratada como idéntica‑upstream en OpenDJI pero **no la verificamos**. **NO hay volcado/firmware propio.** | — | n/a (sin dump) | 🟡 solo fotos + convención de alcance (no se cambia N3) | ❌ ninguno (de firmware) | `AGENTS.md` (alcance N3), `temas/APORTE_OPENDJI_PLAN.md` | fotos en `captures/sparrow2-ceva-tools-20261212/.../02_Placas/` (`N3_*.jpg`; ver `SHA256SUMS.txt`) |
| **Perfiles de módem por dron** (O4 Pro=`za530_pro`, Mini 4 Pro=`wa140`, O3=`wm1695`, +8) | Firmware stock del **receptor Sparrow2 por dron** (vive en el `/vendor` de la G3; cargado según `pigeon_current_type`). 11 perfiles × builds. **SÍ los tenemos todos.** | `IM*H` v2 PRAK/TBIE (+ `SDRH` nvram en claro) | Cifrado; **dsp de varios perfiles descifrado por oráculo** | ✅ cabeceras + huellas (`cksum_plain`) por dron; dsp de 6 perfiles + barrido 40/40 en claro | 🟡 parcial | `temas/SPARROW2_FW_FINGERPRINTS.md`, `temas/STOCK_MODEM_FW_RE.md`, `temas/DSP_ISA_RE.md` H13‑14 | `scripts/sparrow2_fw_manifest.json` (55 imágenes) |
| **Fotos de teardown de otro silicio** (evidencia, no firmware) | `02_Placas/`: `O4_PCB_*`, `O4_Pro_*`, `P1_BGA/macro` (= SoC de la V2), `Avata_2_S2`, `S1_marca_visible` | JPG | en claro (imágenes) | ✅ usadas para identificar el DSP (CEVA‑X/XC) y el linaje P1/Sparrow2 | 🟡 (identificación visual) | `temas/DSP_CEVA_TOOLKIT.md`, memoria `sparrow2-dsp-ceva-xc` | `captures/sparrow2-ceva-tools-20261212/.../SHA256SUMS.txt` |
| **Pack de herramientas/manuales CEVA** (no firmware DJI) | `captures/sparrow2-ceva-tools-20261212/`, `-trace32-20261212/`, `captures/incoming/ceva_sparrow2_zip/` | PDF (X1622, XC4500…), tablas `seewa-eks`, `NXP_SPF2`, `NuttX/arch/ceva/xc5`, TRACE32 | en claro | ✅ base del desensamblador/ISS del DSP | ✅ profundo (tooling) | `temas/DSP_CEVA_TOOLKIT.md`, `temas/HANDOFF_DSP_CEVA_TRACE32.md` | sus `SHA256SUMS.txt` |

**Nota de alcance:** la V2 es investigación **parkeada** (desktop, 0 riesgo; el par bueno no se
reflashea). Para un proceso profundo tipo‑G3 en la V2 haría falta una unidad de sacrificio o leer su
FW en read‑only; hoy **no tenemos ni un volcado de firmware de la V2 ni de la N3** — solo hardware,
fotos y recon. El firmware de **otros drones** (los perfiles de receptor) **sí** lo tenemos completo,
porque viaja dentro del `/vendor` de la propia G3.

---

## Commits

| Hash | Asunto |
|---|---|
| `cca9979` | docs(fw): inventario de artefactos de firmware y nivel de RE (07_INVENTARIO_FIRMWARE_RE) |
| `f7bd377` | docs(fw): registrar hash del commit inicial |
| `a39f14e` | docs(fw): apéndice "Otras plataformas" + 2ª pasada (DSP via TRACE32 ISS/XC4500, perfiles por dron, correcciones) |

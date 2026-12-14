# Plan de aporte a OpenDJI (LAP87) — qué subir, qué NO, y commits acotados

> **Estado:** ⛔ **CERRADO por LAP87 (2026-12-08):** https://github.com/LAP87/OpenDJI/pull/3 — cerrado por política de procedencia de su `CONTRIBUTING.md`; **nada se mergeó ni filtró** upstream. Decisión: **no publicar; conservar interno** en `visualRea`. Fork `user/OpenDJI`, rama `contrib/g3-1600-and-firmware-channel`, 7 commits sobre `c140dbf` (quedan solo en el fork). Contexto completo: `OPENDJI_ECOSISTEMA_G3_APORTES.md` §Paso 14.
> **Autorización:** Felipe confirmó dejarlo **público** (2026-12-07). **Diff verificado limpio**
> (scan del diff completo, +921/−5): sin seriales/`device.id`/`boot_id`/usuario/email/IP, sin
> claves AES del WS (`d93fedf0…`/`e86aada3…` — solo se documenta el *método*), sin binarios ni
> formatos de the third-party framework; los hashes de 32–64 hex son todos de firmware DJI **stock** (manifiesto).
> **Nota:** lo abrió una sesión paralela (misma identidad); los borradores de Gemini en
> `REA-QWEN/work/opendji-drafts/` quedaron redundantes.
> **Fecha:** 2026-12-07.
> **Repos externos (clonados solo-lectura en `REA-QWEN/work/ext/`, carpeta ignorada):**
> - OpenDJI: https://github.com/LAP87/OpenDJI (MIT; N3 `ZV300` + G3 `ZV902` fw **1400**)
> - analoG3 (nuestro instalador ya liberado): https://codeberg.org/joyktizzar3/analoG3 (`wtfosG3-analog.zip`)

## 0. Mecánica y reglas (de su `SECURITY.md`)

- Contribuir por **fork + Pull Request** (no push directo a LAP87).
- **PROHIBIDO** subir: binarios de firmware/vendor (`*.img`, `bootarea*`, archivos de firmware), **binarios de the third-party framework** (`.so`, `the third-party framework-removal`, `pluginloaderd`, instalador sellado), **keys**, seriales/ADB IDs, MACs, IPs, rutas/usuarios personales, **flight logs**. Solo hardware propio. **RX-only** (nada de TX).
- Estilo OpenDJI: **findings verificados + método**, nunca binarios. Cuando no se puede subir un fichero (p.ej. una imagen de firmware), se sube **el método para reproducirlo/obtenerlo**.

## 1. Clasificación de lo nuestro

### ✅ SE PUEDE aportar a OpenDJI (firmware/hardware DJI, descubrimiento independiente, NO the third-party framework)

| Hallazgo nuestro | Por qué es aportable | Hueco en OpenDJI |
|---|---|---|
| **G3 fw `01.00.1600` / build `38460`**: root, SELinux, árbol de particiones, deltas vs `1400` | Es firmware DJI de un build que ellos NO tienen (solo `1400/32055`) | `g3-root-and-comparison.md` es solo `1400` |
| **`/cali/sdr/nvram/pigeon_current_type` = `za530_pro`** + tabla de perfiles (`za530_pro`/`wa530`), y prop **`dji.sdrs_agent_service`** / `init.svc.dji_sdrs_agent` | Facts del **agente SDR stock** y su NVRAM (firmware), no de the third-party framework | Ellos dicen die `wa521`; no mencionan `pigeon_current_type` ni la prop |
| **`ro.boot.json` → json `self_lib` → `dji_glasses` dlopea `.so` en arranque** (gancho nativo persistente, dominio `dji_services`) | Es una **feature del firmware DJI** (the third-party framework solo la usa); resuelve su "boot-persistent LD_PRELOAD **disproven**" | Abierto/negativo en `selinux-and-injection.md` |
| **Ruta E — Assistant 2 install en vivo**: WS local `:19870` AES-256-CBC (método de extracción de las claves de sesión), IM*H v2 USB `0x00/0x2A→BC` validado byte a byte; `antirollback=0` en G3 `0900–1600` | Protocolo oficial de actualización (firmware), reproducible sin publicar secretos | Solo mencionan Assistant 2 para downgrade y whitebox estático; no el canal WS |
| **Matriz firmware/crypto ZV902 (G3)** `0900–1600`: IM*H v2, `UFIE` desde `1500+`, `md5_unsign`, plaintext vs cifrado | Complementa su matriz **ZV300** con la familia **ZV902** | `zv300-firmware-matrix.md` es solo ZV300 |
| **DUML/DUSS**: correlación `libduml_rpc/dn/payload` ↔ framing v1, DUSS `0xDEAD1221` (solo lo que les falte) | Protocolo firmware | Tienen `duml-and-duss.md`; aporte marginal |

### ❌ NO se puede subir a OpenDJI (IP de the third-party framework / fuera de su política)

| Qué | Motivo |
|---|---|
| Binarios de the third-party framework (`libgoggles_ui.so`, `libanalog_loader.so`, `pluginloaderd`, `the third-party framework-removal`, libs `/vendor/libthe third-party framework-*`, blobs `VARTD001`) | IP de the third-party framework + política "no vendor/propietario binarios" |
| `install-the third-party framework.ps1`, `Build-InstallerBundle.ps1`, los `wtfosG3-*.zip` | Son **copy-install de the third-party framework** (contienen binarios de the third-party framework). Ya públicos en **analoG3** (referenciar, no subir a OpenDJI) |
| Formatos de fichero de the third-party framework como "instrucciones para clonar" (`AVSTATE1`, store **VFR**/CRC32, `.s2.lock`/`.state` sembrado, `goggles-ui-*.conf`) | Es cómo funciona **the third-party framework por dentro**; OpenDJI **rechaza the third-party framework** → no encaja. Va a wtfos/analoG3 |
| Cualquier key, device.id, serial, usuario, flight log | Prohibido |

> **"Instrucciones en vez de ficheros":** en OpenDJI aplica a **firmware** (subir el método, no la imagen). Las instrucciones para crear ficheros **equivalentes de the third-party framework** (seed `.state` AVSTATE1, lock 0600, pre-confiado del cert, uninstaller vía `the third-party framework-removal`) **NO van a OpenDJI** (política anti-the third-party framework); su sitio es la documentación del **wtfos/analoG3**.

## 2. Commits acotados propuestos (fork, rama `contrib/g3-1600-and-firmware-channel`)

Cada commit = un doc nuevo bajo `findings/`, en inglés, estilo OpenDJI (status ✅/⚠️/❌ + método), **sin binarios ni secretos**. `analoG3` solo como "prior art" del ecosistema.

1. **`findings/firmware/zv902-g3-firmware-matrix.md`** — Matriz ZV902 `0900–1600`: IM*H v2, `UFIE` desde `1500`, `antirollback=0`, `md5_unsign`, plaintext/cifrado por módulo. Método: Assistant 2 + verificación SHA-256 offline.
2. **`findings/firmware/dji-assistant2-install-channel.md`** — Ruta E: WS `:19870`, método de extracción de la clave AES-256-CBC de sesión (sin publicar claves), framing IM*H v2, handshake USB `0x00/0x2A→0xBC` validado vs CDN.
3. **`findings/root-and-security/g3-1600-root-and-deltas.md`** — G3 `01.00.1600`/`38460`: root (confirmar `07/60..65`), SELinux, particiones y deltas vs `1400`.
4. **`findings/root-and-security/ro-boot-json-native-injection.md`** *(el más valioso)* — gancho firmware de inyección persistente en arranque; resuelve su "boot-persistent LD_PRELOAD disproven". Documenta **el mecanismo del firmware** (no libs de the third-party framework): apuntar `ro.boot.json` a tu **propio** loader, con nota de reversión segura (restaurar `default.prop` stock).
5. **`findings/sdr/stock-sdrs-agent-ownership.md`** — agente SDR **stock**: `dji.sdrs_agent_service`, `pigeon_current_type=za530_pro`, tabla de perfiles, modelo de "propiedad S2" del módem, **desde el firmware** (sin el loader de the third-party framework).
6. **índice** — actualizar `findings/README.md` + `FINDINGS_LOG.md` con las 5 entradas (status/método/fecha).

> **Verificación previa:** cada doc marca ✅ solo lo confirmado en hardware (2ª G3, build 38460) y ⚠️ lo estático. Pasar linter de privacidad (grep serial/usuario/keys/IP) sobre los ficheros nuevos antes de commitear.

## 3. Qué NO toca OpenDJI (va a wtfos/analoG3 si el usuario quiere)

Instrucciones para reproducir el instalador de the third-party framework (copy-install), seed `.state` AVSTATE1, gate S2 (lock 0600), fix settings VFR 0600, pre-confiado del cert WinUSB, uninstaller vía `the third-party framework-removal`. Todo **específico de the third-party framework** → documentación wtfos/analoG3, no OpenDJI.

## 4. Ejecución y estado del PR (`✅` 2026-12-07)

- **Fork y rama:** `user/OpenDJI` → `contrib/g3-1600-and-firmware-channel` (basada en `LAP87/OpenDJI@c140dbf`), identidad pública noreply (`107932071+user@users.noreply.github.com`).
- **PR abierto:** https://github.com/LAP87/OpenDJI/pull/3
- **7 commits atómicos publicados:**
  1. `13e4ff3` — `findings/firmware/zv902-g3-firmware-matrix.md`
  2. `7129bf5` — `findings/firmware/dji-assistant2-install-channel.md`
  3. `50c16ff` — `findings/root-and-security/g3-1600-root-and-deltas.md`
  4. `3be03c9` — `findings/root-and-security/ro-boot-json-native-injection.md`
  5. `17006b1` — `findings/sdr/stock-sdrs-agent-profiles-and-ownership.md` *(fusión consolidada con los detalles extra de `stock-sdrs-agent-ownership.md` + tamaños verificados de `wa233` y digests SHA-256 verificados de `za530_pro`)*
  6. `b96015b` — `sdr/s2_profile_preflight.py` + `sdr/README.md` (`--selftest` PASS)
  7. `5e4a285` — índices (`findings/README.md`, `findings/FINDINGS_LOG.md`) y limpiezas menores (`g3-root-and-comparison.md`, `selinux-and-injection.md`, `mods/mods/analog-menu/README.md`)
- **Validaciones previas al push:** `python sdr/s2_profile_preflight.py --selftest` PASS; barrido de privacidad/política `SECURITY.md` §3 con 0 fugas (sin seriales, claves, rutas personales, binarios ni menciones a the third-party framework).
- **Dejado fuera a propósito (opcional para PR posterior):** `REA-QWEN/work/opendji-drafts/analog/analog-quick-toggle/` (esqueleto C sin `build.sh`/`test_host.sh` ni prueba en hardware; OpenDJI ya tiene `sdr-view` + `analog-menu`).

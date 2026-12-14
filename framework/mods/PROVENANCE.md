# PROVENANCE — `framework/mods/`, `framework/sdr/` y `framework/inject/`

> **Importado a `visualRea` en dos tandas (2026-12-08)** para que **todo** nuestro desarrollo viva en
> nuestro repo y **no dependamos del fork** our OpenDJI fork ni de worktrees locales ignorados.
> - **1ª tanda (anti-pérdida):** loader + instalador `ro.boot.json` — vivían **solo** en un worktree
>   local ignorado (`REA-QWEN/work/opendji-wt-boot-json/`, rama `contrib/g3-ro-boot-json-loader`)
>   **sin copia en ningún remoto** (punto único de fallo).
> - **2ª tanda ("trae todo"):** el resto de los aportes, que sí tenían copia en el fork pero deben
>   vivir aquí: backend VOP, port menu-inject G3, mejoras SDR/analógico, preflight 1600, y el
>   verificador de higiene de repo. Base MIT upstream vendorizada para auto-contención.
>
> **Procedencia por rama del fork** (todas salen del merge-base `c140dbf` = `upstream/main` HEAD):
> `vop-hardware-display-backend`=`ae23ec4` · `g3-menu-inject-support`=`fc985c5` ·
> `analog-v2-vop-and-sdr-improvements`=`1ec4512` · `g3-1600-and-firmware-channel`=`5e4a285` ·
> `docs-dev-and-documentation-rules`=`ef3808a`.

## Licencia y base

- **Licencia:** **MIT**. El subárbol `mods/` deriva del proyecto open-source **OpenDJI**
  (`https://github.com/LAP87/OpenDJI.git`) @ commit `c140dbf24e30af73329390961a078cb39a349c94`
  (2026-12-07). Se conservan `framework/mods/LICENSE` (MIT) y `framework/mods/NOTICE`.
- **⚠️ NOTICE:** el framework `mods/` sigue el patrón de arquitectura de proyectos **AGPL-3.0**
  (`natartos`, `toolya` de grom-labs) — ver `framework/mods/NOTICE`. Sin efecto para uso interno
  (no publicamos); si algún día se publica, preservar ese NOTICE y evaluar la lineación AGPL.

## Qué es base MIT (upstream, sin modificar o casi) vs nuestro

| Archivo | Origen | Modificación nuestra |
|---|---|---|
| `framework/mods/api.h`, `hookkit.h` | OpenDJI MIT `c140dbf` | sin cambios (ABI de mods) |
| `framework/mods/Makefile`, `LICENSE`, `NOTICE` | OpenDJI MIT `c140dbf` | Makefile puede necesitar ajuste de rutas tras la reubicación |
| `framework/mods/loader/loader.c` | base OpenDJI `loader.c` | **nuestro:** modo aditivo `self_lib` (carga boot-persistente vía `ro.boot.json` del `libduml_frwk.so` stock, yield 20 ms contra deadlock del linker bionic, `promote_self_global` RTLD_GLOBAL, flock crash-guard, kill-switch `DISABLED`). Ruta `LD_PRELOAD` idéntica a upstream. |
| `framework/mods/loader/loader_config.h` | **nuevo nuestro** | lógica pura (detección de modo, resolución de mods dir, filtro de candidatos, crash-guard) testeable en host |
| `framework/mods/loader/test_loader.c` | **nuevo nuestro** | 39 tests host de `loader_config.h` (incl. equivalencia `LD_PRELOAD` con upstream) |
| `framework/mods/loader/{test_health.c,test_hookkit.c,test_host.sh,marker.h}` | mixto base+nuestro | tests host (requieren Linux: `-rdynamic`/`dlfcn.h`) |
| `framework/inject/g3_boot_json_install.py` | **nuevo nuestro** | instalador/reversor seguro del hook `ro.boot.json` para G3 `1400`/`1600` (fail-closed por `ro.product.device`+build, `--dry-run` por defecto, `--revert`, `--selftest` 30/30, `--install` exige `--yes --i-own-this-device`) |

### 2ª tanda — aportes rescatados del fork (2026-12-08)

Clasificación según el diff de cada rama contra el merge-base `c140dbf`: **nuestro** = archivo
añadido/modificado por nosotros en esa rama; **base MIT** = idéntico al ancestro upstream, vendorizado
para que `framework/` compile sin el fork.

| Archivo | Rama dueña | Clasificación |
|---|---|---|
| `framework/sdr/dji_vop_display.{c,h}`, `dji_vop_probe.c`, `test_dji_vop_display.c` | `vop-hardware-display-backend` | **nuevo nuestro** (backend de display por hardware VOP/DUSS) |
| `framework/sdr/build.sh`, `sdr/README.md` | `vop-hardware-display-backend` | **nuestro** (modificado) |
| `framework/sdr/fm_cvbs_demod.{c,h}`, `s2_ap_bringup.py`, `s2_ap_hook.c`, `s2_sdr_daemon.c` | `analog-v2-vop-and-sdr-improvements` | **nuestro** (modificado; mejoras analog v2) |
| `framework/sdr/s2_profile_preflight.py` | `g3-1600-and-firmware-channel` | **nuevo nuestro** (preflight de perfiles Sparrow2 1400/1600) |
| `framework/mods/mods/menu-inject/{menu_inject.c,mod.json,test_menu_inject.c,README.md}` | `g3-menu-inject-support` | **nuestro** (modificado; port menú nativo G3) |
| `framework/mods/mods/analog-menu/README.md` | `g3-1600-and-firmware-channel` | **nuestro** (modificado) |
| `framework/mods/tools-dev/check_repo.py`, `hooks/{pre-commit,pre-push}` | `docs-dev-and-documentation-rules` | **nuevo nuestro** (verificador de higiene de repo; `--selftest` ALL PASS) |
| Resto de `framework/sdr/*` (die-usb/, iq_inspect.py, s2_*.{c,py,ld}, sparrow2_lk_dump.py, test_fm_cvbs.c, wtfg3_analog_start.sh) | OpenDJI MIT `c140dbf` | base MIT vendorizada |
| Resto de `framework/mods/mods/*` (display-hook, input-guard, sdr-view, analog-menu/*, menu-inject/{build.sh,test_host.sh}), `mods/host/*.py`, `mods/README.md`, `mods/Dockerfile` | OpenDJI MIT `c140dbf` | base MIT vendorizada |

> **No traído a propósito** (regla interna, no OpenDJI): la prosa de gobernanza del fork
> (`CONTRIBUTING.md`, `.github/pull_request_template.md`, `findings/TEMPLATE.md`). Nuestras reglas
> viven en `AGENTS.md` y `docs/`. Las bitácoras `findings/**` del fork son documentación de RE que ya
> está reflejada en `docs/temas/` de `visualRea`.

## Verificación (host, 2026-12-08)

- `loader.c` compila con NDK r25c `-Werror` 0 warnings → `libwtfg3_loader.so` 21648 B, ELF64 AArch64 DYN,
  exporta solo `wtfg3_frames_flowed`/`wtfg3_health_active`/`wtfg3_health_signal` (vía `framework/buildkit/Build-Plugin.ps1`).
- `test_loader.c` 39/39 PASS (gcc host). `g3_boot_json_install.py --selftest` 30/30 PASS.
- `framework/mods/tools-dev/check_repo.py --selftest` ALL PASS (host).
- **2ª tanda build-verify (NDK r25c + gcc 16.2.0, 2026-12-08, sin instalar nada):** host test VOP
  `test_dji_vop_display` **140 checks / 0 fallos**; `fm_cvbs_demod` host test PASS. Cross-compile
  aarch64 limpio (`-Wall -Wextra`, 0 warnings) de `dji_vop_display.c`, `dji_vop_probe.c`,
  `fm_cvbs_demod.c`, `s2_sdr_daemon.c`. Mods `.so` bionic aarch64: menu-inject (2 variantes, símbolos
  `wtfg3_mod_entry`/`natartos_mod_init`/`natartos_mod_register`), analog-menu, display-hook, input-guard,
  sdr-view — todos compilan. Detalle en the independence ledger (ledger).
- Barrido de privacidad de la 2ª tanda: sin email/usuario/rutas personales/IPs/seriales. Único match
  es un fixture de test con el fingerprint **público** del build (`e3t_zv902 ... 32055`), no secreto.
- **Nada probado en gafas.** `test_health`/`test_hookkit` y los tests de los mods/VOP requieren Linux
  (WSL+gcc) o device; el host Windows (mingw) no tiene `dlfcn.h`/`-rdynamic`/headers `linux/input.h`.

## Pendiente

- ✅ **Rescate del fork completado (2ª tanda, 2026-12-08):** VOP, menu-inject, SDR/analog v2, preflight
  1600 y `check_repo.py` ya viven en `framework/`. Nada de nuestro código depende ya del fork.
- ✅ **Build-verify hecho (2026-12-08):** VOP + menu-inject + resto de mods compilan a aarch64;
  host tests VOP/fm_cvbs PASS. Pendiente solo lo que exige Linux (`-rdynamic`/`dlfcn.h`/`linux/input.h`
  → WSL+gcc o device) y los binarios bare-metal cortex-m7 (`arm-none-eabi-gcc`, no instalado).
- ✅ **Makefile ajustado (2026-12-08):** `test-health` ahora llama a `../inject/g3_boot_json_install.py`
  (no al viejo `../tools/root/`). Verificado: installer `--selftest` 30/30 y los self-tests host de Python
  (`mod_toggle`, `menu_actions`, `test_field_health`) PASS por las rutas del Makefile. El `check_repo.py`
  vive en `framework/mods/tools-dev/` (el Makefile no lo referencia).

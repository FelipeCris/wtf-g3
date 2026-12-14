# Aportes al Ecosistema OpenDJI para Goggles 3 (`ZV902`) — 4 Frentes Paralelos

> **Inicio:** 2026-12-07 10:47 COT · **Estado:** ⛔ **CERRADO hacia OpenDJI / ✅ conservado interno** (ver [Paso 14](#paso-14-2026-12-08--cierre-los-6-pr-cerrados-por-lap87-decisión-interna)).
> **Política:** 100 % *clean-room* sobre firmware stock DJI (`01.00.1400` OTA + `01.00.1600` `/system` & `/vendor` inmutables) y código MIT original de OpenDJI. **Cero** binarios, código ni formatos de the third-party framework. **Cero** acciones contra hardware físico.  
> **Resultado (2026-12-08):** los **6 PR** (`#3 #6 #7 #8 #9 #12`) fueron **cerrados por LAP87** por su política de procedencia (`CONTRIBUTING.md`: no acepta material derivado de firmware propietario decompilado ni referencias al producto comercial "the third-party framework"); **nada se mergeó, nada se filtró** upstream. Decisión de Felipe: **no publicar fork ni repo**; se mantiene todo **interno** en `visualRea` (un solo repo) y se toma de OpenDJI solo lo que sea **MIT y útil** con atribución.

---

## 1. Mapa de Frentes Paralelos → PRs Independientes

Cada frente trabaja aislado para generar un **Pull Request independiente y enfocado** en `LAP87/OpenDJI`, facilitando la revisión de LAP87:

| Frente | Objetivo | Rama / PR destino | Estado | Artefactos locales |
|---|---|---|---|---|
| **Frente 1 (VOP Backend)** | Módulo MIT freestanding `sdr/dji_vop_display.{h,c}` (ioctl directo `/dev/dji_display` + `/dev/ion`, NV12 + ARGB, `SET_SCALE` 4:3/16:9, `SET_BLENDING` `order=0`, ring 4 buffers) + NV12 en `fm_cvbs_demod` + `--vop` opt-in en `s2_sdr_daemon` + test host mock + cross-compile aarch64 | `contrib/vop-hardware-display-backend` → **[PR #8](https://github.com/LAP87/OpenDJI/pull/8)** | ✅ Enviado (sin probar en hardware) | `REA-QWEN/work/ext/opendji-fork-contrib/` (rama) · borrador en `REA-QWEN/work/opendji-pr-vop/` |
| **Frente 2 (UI Nativa G3)** | RE *clean-room* de `/system/lib64/libew_gls.so` stock (G3 `1400` y `1600`) para portar `mods/mods/menu-inject/` de N3 `0900` a Goggles 3 (`1400` y `1600`), con test host y cross-compile NDK API 28 | `contrib/g3-menu-inject-support` | `contrib/g3-menu-inject-support` → **[PR #9](https://github.com/LAP87/OpenDJI/pull/9)** ✅ Enviado (sin probar en hardware) | `REA-QWEN/work/opendji-wt-menu-inject/` (worktree) |
| **Frente 3 (Persistencia G3)** | Adaptación de `mods/loader/loader.c` para carga nativa vía `ro.boot.json` + `self_lib` (sin `LD_PRELOAD` ni deadlock bionic, `flock` + `DISABLED`) + instalador/reversor seguro `tools/root/g3_boot_json_install.py` (`--dry-run`, `--revert`, `--selftest`) | `contrib/g3-ro-boot-json-loader` | ✅ **Completado internamente** (relevo Gemini Neon, auditado por el coordinador; host-verified, 0 warnings `-Werror`, clean-room, sin secretos; **nada probado en gafas**). Bitácora [`OPENDJI_FRENTE3_BOOT_JSON.md`](OPENDJI_FRENTE3_BOOT_JSON.md); runbook de hardware [`OPENDJI_FRENTE3_PRUEBA_HARDWARE.md`](OPENDJI_FRENTE3_PRUEBA_HARDWARE.md). | `REA-QWEN/work/opendji-wt-boot-json/` (worktree, 4 commits: `0deda22` loader_config.h+tests, `783e90c` loader.c self_lib, `f7bcf6c` instalador, `7b75b89` wiring) + artefactos `REA-QWEN/work/opendji-frente3-hwtest/` |
| **Frente 4 (Firmware G3: DVR / USB / Telemetría / HW)** | RE *clean-room* stock G3: (a) `duss_hal_venc_*` para DVR H.264/MP4 hardware, (b) composiciones USB `rndis+adb` y `uvc` (`init.e3t.usb.rc` / `setup_usb.sh`), (c) telemetría real batería/temp/`armed`, (d) `zv902_gui_input.json` (táctil `event1` + 5D), `dcam` passthrough e Iris6 | `contrib/g3-firmware-venc-usb-telemetry` | `contrib/g3-firmware-venc-usb-telemetry` → **[PR #12](https://github.com/LAP87/OpenDJI/pull/12)** ✅ Enviado (docs, estático) | `REA-QWEN/work/opendji-wt-firmware-hw/` (worktree) |
| **Frente 5 (Reglas de desarrollo y documentación)** | PR solo de documentación que propone a OpenDJI las reglas que nos funcionaron en `<REPO_ROOT>`: etiquetas de evidencia ✅/🟡/❌, bitácora viva, relevo, índice, commits atómicos, política de evidencia pesada, sin secretos ni límite de tamaño, hardware solo con autorización, *clean-room* | `contrib/docs-dev-and-documentation-rules` → **[PR #7](https://github.com/LAP87/OpenDJI/pull/7)** | ✅ Enviado | `REA-QWEN/work/opendji-wt-dev-rules/` |

---

## 2. Bitácora en Tiempo Real

### Paso 1 (2026-12-07 10:47 COT) — Creación de bitácora y lanzamiento de 4 subagentes Gemini Neon
- Documento vivo creado e indexado en `docs/INDEX.md`.
- Se lanzan 4 subagentes Gemini Neon en paralelo sin solapamiento de carpetas; cada hallazgo se registrará aquí en el instante en que reporte cada frente.

### Paso 2 (2026-12-07) — Relevo Gemini → Claude: inventario real del trabajo dejado
- **Motivo:** Gemini Neon se quedó sin cuota. Claude Opus 5.5 asume como coordinador.
- **✅ Estado encontrado (verificado en disco, no hay ramas ni PRs creados):**
  - Frente 1: borrador `REA-QWEN/work/opendji-pr-vop/dji_vop_display.{h,c}` (671 + 1367 líneas), **sin** CLI `dji_vop_probe`, sin tests y sin integrar en `build.sh`.
  - Frente 2: solo una copia `tmp_ew_1400.so` (sin análisis).
  - Frente 3: copia de `mods/loader/loader.c` + `api.h` modificados y `loader_config.h` nuevo (522 + 259 líneas), sin instalador ni tests.
  - Frente 4: solo 5 logs de Ghidra (`_ghidra_{264_drv,hal_venc_impl,hevc_enc,vcodec_api,venc_test}.log`).
- **Decisión:** cada frente se desarrolla en su propio *git worktree* del fork (`REA-QWEN/work/opendji-wt-*`, ramas desde `upstream/main`) para tener PRs independientes sin depender del PR #6 abierto. Frente 1 lo continúa el coordinador; Frentes 2, 3 y 4 van a subagentes Opus 5.5 (high); Frente 5 va a Sonnet 5.5. Política de `AGENTS.md`: el coordinador revisa y verifica antes de publicar.
- **Nuevo Frente 5** (pedido por Felipe): PR propio que recomienda a OpenDJI reglas de documentación y desarrollo basadas en lo que funcionó en este repo.

### Paso 3 (2026-12-07) — Frente 1: verificación independiente del ABI `DISP_GET_FEATURE` (`0xc4204403`)
- **Por qué:** el borrador de Gemini declaraba offsets por VOP y por plano que **no** estaban en `REA-QWEN/work/duss_display_plane_re.md` ni en el doc del PR #6.
- **Método:** desensamblado `llvm-objdump` de `ioctl_disp_get_feature` (`0x77d74`) en `captures/full-dump-20261204-160932/system/lib64/libduml_hal.so` (G3 `1600`), y correlación de los registros con las cadenas de log `0xaad79` / `0xaae04`. La primera prueba con el post-script de Ghidra falló porque el nombre de la función no coincidía (`Functions not found`), así que se pasó a objdump.
- **✅ Confirmado** (buffer de ioctl en `sp+184`):
  - Global (`vop=4`, `plane=9`): `+0x18` `vop_nums` y `+0x1c` `vop_bitmap`, leídos como un solo `u64`. El bitmap se recorre bit a bit para enumerar VOPs.
  - Por VOP (`vop=v`, `plane=9`), según el log `"vop[%d]: planes: 0x%x, workmodes: 0x%x, ports: 0x%x, caps: 0x%x, src: 0x%x"`: `+0x18` id (byte), `+0x20` **planes**, `+0x34` **workmodes**, `+0x30` **ports**, `+0x3c` **caps**, `+0x38` **src**.
  - Por plano (`vop=v`, `plane=p`), según el log `"vop[%d]-plane[%d]: format nums: %d, caps: 0x%x, src: 0x%x"`: `+0x20` bitmap de formatos de **64 bits** (el número de formatos se calcula contando bits), `+0x30` **caps** y `+0x34` **src**.
- **🟡 Hipótesis:** `+0x1c` del struct por VOP se copia, pero no aparece en el log; el nombre `plane_nums` no está confirmado.
- **Resultado:** los `_Static_assert` del borrador coinciden con el binario stock. El ABI de Gemini queda validado en este punto.

### Paso 4 (2026-12-07) — Frente 1: corrección de *teardown*
- `dji_vop_close()` liberaba el plano justo después de deshabilitar el *blending*. Se añade una espera best-effort de **40 ms** (≥ 1 período de frame entre 25 y 60 Hz) antes de `DISP_VOP_OVL_RELEASE` (`0xc4204461`), siguiendo el patrón de §4.5 del doc de PR #6, para no liberar un buffer ION que la VOP aún está escaneando. En `DisplaySink::stopVideo` se observa además un código de reintento `-1012` en `release_plane` (`duss_display_plane_re.md` §3).

### Paso 5 (2026-12-07) — Frente 5: reglas de desarrollo y documentación → **PR #7** (primero, por pedido de Felipe)
- **Por qué primero:** para que los subagentes de los Frentes 1 a 4 trabajen ya sobre estas reglas.
- **Principio de diseño:** **extender** las convenciones que OpenDJI ya tiene (badges ✅/⚠️/❌, `FINDINGS_LOG.md`, `LEXICON.md`, `SECURITY.md`), no imponer las nuestras tal cual. Nuestro 🟡 equivale a su ⚠️. **✅ Observado** en `CHANGELOG.md` upstream: LAP87 *podó* los archivos internos de handoff y de agentes del repo público, así que la regla es **no** versionar handoffs ni prompts y llevar el contexto en la descripción del PR.
- **Traducción de nuestras reglas (`AGENTS.md`, `docs/GIT_STRATEGY.md`, `scripts/check_repository.py`) a OpenDJI:**
  - Evidencia por afirmación (binario + firmware + offset, o dispositivo + firmware + comando + salida); ❌ con alcance; "un test aprobado no prueba el hardware" (§1).
  - Documentar en el momento, en el mismo PR, incluidos los intentos fallidos y la lista de *pending hardware checks* (§2).
  - *Clean-room*: solo firmware stock y código MIT original (§3).
  - Código seguro para hardware: primero modo de solo lectura, reversible, que falle de forma segura, volátil por defecto (§4).
  - Convenciones de código: link freestanding sin símbolos indefinidos, `_Static_assert` del ABI, syscalls inyectables para tests con kernel mock (§5).
  - Git: un tema por PR, PRs independientes, Conventional Commits con `research`, `git add` con rutas explícitas (§6).
  - Higiene: 5 MiB y sin datos privados (§7).
  - Agentes de IA: revisión humana, sin hardware ni secretos sin autorización, contrato explícito, worktrees separados (§8).
- **Archivos (3 commits atómicos `39dffde`, `14640f5`, `3f2fdbf` en `user/OpenDJI@contrib/docs-dev-and-documentation-rules`):** `CONTRIBUTING.md`, `findings/TEMPLATE.md`, `.github/pull_request_template.md`, `tools/dev/check_repo.py` + `tools/dev/hooks/{pre-commit,pre-push}` (opt-in, solo stdlib; port de nuestro `check_repository.py` ampliado con rutas prohibidas de `SECURITY.md` §3, archivos forzados con `-f`, claves y tokens, y aviso de rutas personales), y enlaces en `README.md`, `findings/README.md`, `tools/README.md` y `CHANGELOG.md`.
- **✅ Verificado (host):** `check_repo.py --selftest` 9/9 PASS; `--strict tree` y `history` OK sobre el `main` actual de OpenDJI (sin falsos positivos); los 3 commits se hicieron con el hook activo; blobs en LF, `100755` en el script y los hooks, y sin datos personales en el diff (grep de usuario y rutas).
- **❌ Fallo intermedio (registrado):** el checker se bloqueó **a sí mismo**, porque los fixtures del self-test contenían literalmente el marcador `PRIVATE KEY` y una ruta `C:\Users\<nombre>`. Ahora se arman en tiempo de ejecución. También fallaron dos intentos de commit por *heredocs* encadenados con `&&` en bash; se resolvió con mensajes en archivos temporales (`git commit -F`).

### Paso 6 (2026-12-07) — Lanzamiento de subagentes Opus 5.5 (high) para los Frentes 2, 3 y 4
- **Contrato común:** cumplir `CONTRIBUTING.md` (PR #7) y `AGENTS.md`; *clean-room* estricto (solo firmware stock + MIT de OpenDJI, **nada** de the third-party framework; el dump `captures/full-dump-20261204-160932/` tiene un mod instalado, así que todo se contrasta con `snapshots/baseline-20261124/` o con la OTA `REA-QWEN/work/ota_rootfs/01.00.1400/`); **cero hardware**; commits atómicos solo en su worktree, pasando antes `tools/dev/check_repo.py staged`; **sin push ni PR** (los publica el coordinador tras revisar); borrador de PR en `REA-QWEN/work/opendji-wt-*.PR.md`.
- **Documentación en vivo**, un archivo por frente para evitar conflictos entre agentes paralelos: [`OPENDJI_FRENTE2_MENU_INJECT.md`](OPENDJI_FRENTE2_MENU_INJECT.md), [`OPENDJI_FRENTE3_BOOT_JSON.md`](OPENDJI_FRENTE3_BOOT_JSON.md), [`OPENDJI_FRENTE4_FIRMWARE_HW.md`](OPENDJI_FRENTE4_FIRMWARE_HW.md). El coordinador los commitea.
- **Fuentes asignadas:** `libew_gls.so` G3 `1600` (`sha256 3021cebd64993711…`, idéntico en el dump con mod y en el baseline limpio) y G3 `1400` (`47f03ef4cc7ad310…`, copia que extrajo Gemini; el agente debe verificar su procedencia en la OTA).
- Los borradores de Gemini (`opendji-pr-boot-json/`, `opendji-pr-firmware-hw/_ghidra_*.log`) se entregaron como **entrada no confiable** que hay que verificar.

### Paso 7 (2026-12-07) — ❌ Frente 3 detenido; handoff emitido
- **Qué pasó:** el subagente Opus del Frente 3 (carga de `libwtfg3_loader.so` vía `ro.boot.json`/`self_lib` + instalador/reversor `g3_boot_json_install.py`) se detuvo antes de completar la tarea. Es la segunda vez que ocurre con este tema.
- **Estado que dejó:** **sin commits** en `contrib/g3-ro-boot-json-loader` y sin doc `OPENDJI_FRENTE3_BOOT_JSON.md`. Solo quedó material ignorado en `opendji-wt-boot-json/analysis/` (copia de `libduml_frwk` 1600 `frwk1600.so`, su desensamblado `frwk1600.dis`, carpeta `1400/`, logs de Ghidra). Ese material **no se publica** (es un binario del fabricante y está ignorado).
- **Decisión:** no se reintenta en la sesión ni lo hace el coordinador. Queda **pendiente de decisión de Felipe**. Opciones: (a) dejar el Frente 3 fuera; (b) acotarlo a documentación de alto nivel del mecanismo stock ya publicado en el PR #3; (c) que Felipe lo asigne a otro proveedor o configuración de agente.

### Paso 8 (2026-12-07) — Frente 1 terminado → **PR #8** (backend VOP por hardware)
- **Alcance decidido:** solo archivos **nuevos** (`sdr/dji_vop_display.{h,c}`, `sdr/dji_vop_probe.c`, `sdr/test_dji_vop_display.c`, doc `findings/mods-and-ui/vop-display-backend.md`), basados en `upstream/main` y sin tocar `s2_sdr_daemon` ni `fm_cvbs_demod`. Así el PR es independiente del #6, que modifica esos archivos. La integración `--vop` en el daemon queda como PR posterior, cuando haya prueba en hardware.
- **✅ Verificado (host):**
  - `test_dji_vop_display` **140/140**, comprobando **offsets crudos** de cada buffer de ioctl contra un kernel mock, sin usar los structs del header. Cubre orden de llamadas, ioctls prohibidos (timing, puertos, `set_disp_win`, `plane_src_set`), ring lleno → `-EAGAIN`, fallback `VIDEO0` ocupado → `OSD0` sin escalador centrado, limpieza ante fallos (ION #3, `GET_FEATURE` caído, config inválida sin syscalls), orden de *teardown* y matemática BT.601.
  - **Prueba de mutación:** 4 mutantes del código (X de destino, espera de 40 ms, cookie, coeficiente de luma) son detectados por el test.
- **✅ Verificado (build):** `clang --target=aarch64-linux-gnu -nostdlib -static` sin warnings y con `llvm-nm -u` vacío en `-O2/-O3/-Os`. `dji_vop_probe` es un `EXEC` estático de 38.720 B con `_start` en el punto de entrada.
- **❌/🟡 Limitaciones registradas:** no hay `qemu-aarch64` en el host (WSL Ubuntu sin qemu-user), así que la CLI solo está verificada en build; el `build.sh` completo no se puede correr aquí (falta `arm-none-eabi-gcc`), y las líneas nuevas se ejecutaron tal cual. **Nada probado en las gafas.**
- **Corrección de la CLI:** clang avisó `-Wfor-loop-analysis` (incremento doble del índice en el parser de opciones); se corrigió con `i += 2`.
- **Commits** en `user/OpenDJI@contrib/vop-hardware-display-backend`: `050d5e8` (backend), `c9431fe` (tests + CLI + build), `ae23ec4` (docs).
- **Pendientes de hardware (orden):** `--query` (campos y `+0x1c`) → `--bars 5` con la GUI stock → refcount de `VOP_CLOSE` → orden UV y rango → ION cached vs uncached.

### Paso 9 (2026-12-07) — Handoff del Frente 3 + reanudación de los Frentes 2 y 4
- **Regla nueva de Felipe:** cuando un agente **no complete una tarea**, dejar un **handoff** para que Felipe la lleve a otro agente. Handoff del Frente 3: [`OPENDJI_HANDOFF_FRENTE3_BOOT_JSON.md`](OPENDJI_HANDOFF_FRENTE3_BOOT_JSON.md), con estado, fuentes, entregables, reglas y prompt listo para pegar.
- **❌ Error del coordinador (registrado):** interpreté "deja el handoff de los frentes que no terminaron" como "detén los agentes" y paré los subagentes de los Frentes 2 y 4. Ninguno había commiteado; sus bitácoras y el material ignorado quedaron intactos. Felipe aclaró y **se reanudaron con su contexto intacto** (`SendMessage`), para continuar desde donde iban: el Frente 2 iba a escribir el código del port y el Frente 4 los *wrappers* VENC y luego la telemetría.
- **Pregunta abierta de Felipe:** cómo separar en OpenDJI el desarrollo exclusivo de N3, el exclusivo de G3 y el común. **✅ Observado en `upstream/main`:** hoy se mezcla código común con `#ifdef TARGET_G3_1400` (`sdr/s2_ap_hook.c`, 6 bloques; `build.sh` genera `s2_ap_hook_g3.bin`), detección en tiempo de ejecución `zv300`/`zv902` (`s2_ap_bringup.py`, `sparrow2_lk_dump.py`, `adb_enable.py`, `die_status.py`, `safe_restore.py`) y archivos exclusivos por prefijo (`tools/root/n3_auto_root.sh`). `menu-inject` está atado a N3 `0900` con offsets GOT. Recomendación al final de la sesión.

### Paso 10 (2026-12-07) — Regla explícita: los agentes documentan y commitean de forma incremental
- **Motivo (Felipe):** al revisar el relevo, ningún agente tenía commits en su rama de OpenDJI. Las bitácoras de los Frentes 2 y 4 existían, pero solo las había commiteado el coordinador (`1d1595a`), y el Frente 2 tenía `menu_inject.c` modificado sin commitear. Si el agente se cae, ese trabajo se pierde.
- **Regla añadida** en `AGENTS.md` (`a08df28`):
  - bitácora propia por agente, actualizada en cada hallazgo o fallo;
  - el propio agente la commitea en G3, añadiendo solo su archivo;
  - commits (`wip(...)` permitidos) en su rama tras cada paso lógico, nunca más de un paso pendiente;
  - sección "Commits" en la bitácora;
  - el coordinador lo exige en cada contrato y lo verifica;
  - si un agente no completa una tarea, se deja un handoff.
- **Misma regla propuesta a OpenDJI:** `CONTRIBUTING.md` §8.4, commit `723f475`, añadido al **PR #7** (ahora 4 commits).
- **Aplicado en caliente:** se envió la regla a los subagentes en curso de los Frentes 2 y 4 (commit inmediato de lo pendiente + bitácora commiteada por ellos mismos).

### Paso 11 (2026-12-07) — Frente 2 terminado → **PR #9** (menu-inject para G3 `1400`/`1600`)
- **Entrega del subagente:** 5 commits en `contrib/g3-menu-inject-support`, el primero un `wip` hecho bajo la regla nueva (`f8159a5`, `0981c3e`, `9c87d7d`, `86bf69a`, `f25804e`), y su bitácora [`OPENDJI_FRENTE2_MENU_INJECT.md`](OPENDJI_FRENTE2_MENU_INJECT.md), que commiteó él mismo (`7bb731b`, `d2b4771`, `4f893b4`) con sección "Commits".
- **✅ Verificación independiente del coordinador antes de publicar:**
  - `build.sh` con NDK r25c `aarch64-linux-android28-clang`, ambas variantes (`mod_menu_inject.so` 18.296 B, `menu_inject_n3mods.so` 17.176 B), **0 warnings**;
  - test en host (`clang --target=x86_64-linux-android28 -static -DWTF-G3_MENU_TEST`) ejecutado en WSL2: `test_menu_inject: OK (gate, G3 identity, N3 legacy, G3 strict, reload hook, command cycle)`;
  - sin rutas personales en los `.so`, y diff limpio (las únicas coincidencias con "the third-party framework" son líneas de contexto upstream);
  - 11 `_Static_assert` en los offsets verificados.
- **Diseño (resumen):**
  - tabla por firmware con *gate* exacto (`incremental` + `ro.product.device`);
  - en G3, `dlsym` de las `__vmt_*` exportadas, comprobando bias común, Build ID y slots 55/57/60 stock antes de escribir (*fail-closed*);
  - modo estricto G3: solo el menú principal, plantilla tipada, clones exactos de 152/48 B, sin `CoreVerticalList_OnSetNoOfItems` (❌ confusión de tipos en G3).
  - **Ojo:** dos correcciones afectan también a la ruta N3 (vtable de *data source* por clase, fila extra contada solo cuando ya existe); quedó dicho en el PR.
- **Limitaciones:** no hay binario N3 local (los offsets N3 no se re-verificaron); `test_host.sh` (gcc Linux) y el build Docker r27c no se corrieron. **Nada probado en las gafas.** Pendientes de hardware: 5 pasos, empezando por solo-log.

### Paso 12 (2026-12-07) — Frente 4 → **PR #12**; regla "solo G3" (no tocar N3) y §9 de alcance por dispositivo
- **Frente 4 entregado:** 5 commits de docs (`e48130b`, `008c185`, `edd1dd9`, `b7f7dd7`, `66162ba`) y bitácora commiteada por el agente (`fbcf93d`…`45308ec`).
  - **✅ Contraste del coordinador** contra el baseline limpio `snapshots/baseline-20261124/files/`: el bug `[-f /data/wifi_factory` está en `system/bin/setup_usb.sh:145`; `init.e3t.usb.rc` tiene 7 manejadores `sys.usb.config` y los dos `rndis,…,acm` **no** enlazan `acm.0` (solo `acm,adb` lo hace); `f8046000.omc` está en `etc/dji.json`; `recorder_cfg.json` usa 30/30/40 Mb/s para 1440×1080 y 1920×1080.
  - Diff limpio: solo docs, sin rutas personales y sin líneas nuevas sobre the third-party framework.
- **Pregunta de Felipe:** "conocemos las G3, ¿por qué metemos mano en el código de las N3?". **Decisión:** solo cambiamos comportamiento en lo que podemos verificar (G3).
  - **Frente 4:** cambiaba una frase **compartida N3+G3** de `findings/protocol/duml-and-duss.md`. El coordinador la restauró tal cual y dejó la corrección como **nota acotada a G3** (`eebc169`), y el PR lo dice explícitamente.
  - **PR #9 (Frente 2):** su ruta N3 incluía dos "fixes for all targets" (vtable de *data source* por clase, conteo de la fila extra). Se devolvió al subagente del Frente 2 para que deje la ruta N3 **idéntica en comportamiento** al upstream `c140dbf`, demostrado con test, y reporte esos dos puntos solo como texto ("Notes for N3 maintainers (unverified)"). Commits nuevos sin reescribir los ya publicados; el coordinador hará el push después de verificar.
- **Regla escrita:**
  - `AGENTS.md` (G3): alcance por dispositivo en aportes externos.
  - `CONTRIBUTING.md` **§9 Device Scope** en el **PR #7** (`ef3808a`):
    - cambiar comportamiento solo en lo verificable, con otros targets idénticos y probados; reportar en texto lo de otros dispositivos;
    - **un solo `main`, sin ramas largas por dispositivo**;
    - diferencias como **tablas por target** (dispositivo + build) elegidas por identidad exacta (flag de build en bare-metal, detección en runtime en Linux/Android) y *fail-closed*;
    - archivos exclusivos con prefijo `n3_`/`g3_` o en carpeta del dispositivo;
    - lo común con pequeñas diferencias se queda en el archivo compartido y solo la diferencia va a la tabla;
    - etiquetas `[N3]`/`[G3]`/`[N3+G3]` en `FINDINGS_LOG`, scope de commit con dispositivo y títulos de PR.

    Esto responde la pregunta de Felipe sobre cómo organizar N3/G3/común: **por carpetas y tablas dentro de `main`, no por ramas**. La descripción del PR #7 se actualizó con §8.4 y §9.
- **❌ Fallo menor (registrado):** el primer intento de editar el cuerpo del PR #7 falló porque Python de Windows no ve `/tmp` de msys. Se rehízo con `cygpath -w` y se verificó que el cuerpo quedara correcto.

### Paso 13 (2026-12-07) — PR #9 ajustado: la ruta N3 queda idéntica en comportamiento al upstream
- **Entrega del subagente:** commits nuevos encima de los ya publicados (sin reescribir): `93614c5` (ruta N3 idéntica a upstream) y `fc985c5` (docs y notas para mantenedores de N3). Bitácora commiteada por él mismo en G3 (`f4500fd`, `049fa68`).
  - Las dos correcciones (vtable de *data source* por clase y conteo de la fila extra) pasan a funciones **solo G3** (`wrap_ds_g3`, `wrap_size_g3`, `wrap_at_g3`, `prepare_item_g3`, `hook_reload_g3`).
  - En N3 quedan como texto en §6 de `findings/mods-and-ui/g3-menu-inject.md`, "Notes for N3 maintainers (unverified, no code change)".
- **✅ Verificación independiente del coordinador:**
  - **comparación función por función** contra `git show c140dbf` con un extractor por llaves: todas las funciones de la ruta N3 (`patch_ds`, `wrap_size`, `wrap_at`, `install_wrap`, `prepare_item`, `hook_reload`, `hook_dismiss`, `menu_next_cmd`, `menu_action`, `patch_slot`, `sys_*`, `natartos_*`, `wtfg3_*`) son **IDÉNTICAS**;
  - las 7 que difieren (`supported_build`, `resolve_ew`, `refresh_vmts`, `patch_menu`, `late_thread`, `common_init`, `log_line`) solo añaden la selección de target, la rama G3 y logs;
  - `mi_select_target` mantiene para N3 la búsqueda de subcadena del upstream (`ro.build.version.incremental=29024`);
  - `resolve_ew_got` solo devuelve 0 o 1, así que en N3 reintenta igual que upstream y nunca entra en el *fail-closed*;
  - `build.sh` con NDK r25c: 0 warnings;
  - test en host vía WSL2: `test_menu_inject: OK (gate, G3 identity, N3 upstream-identical, G3 strict, reload hook, command cycle)`.
- **Publicado:** push de `contrib/g3-menu-inject-support` (el PR #9 queda con 7 commits) y descripción actualizada: sin "Fixes for all targets", con la ruta N3 idéntica a upstream y la evidencia de equivalencia.
- **Diferencia observable en N3:** una línea de log extra (`target N3 01.00.0900`), además de los mensajes de log para builds no soportados. Nada probado en las gafas.

### Paso 14 (2026-12-08) — Cierre: los 6 PR cerrados por LAP87, decisión interna
- **Qué pasó:** LAP87 **cerró los 6 PR** (`#3`, `#6`, `#7`, `#8`, `#9`, `#12`) en `LAP87/OpenDJI`. Motivo = su **política de procedencia** en `CONTRIBUTING.md`, no calidad ni fuga: upstream **rechaza** material "decompiled, extracted, scraped or copied by hand" de productos propietarios de código cerrado y las referencias a "commercial third-party products by name" (the third-party framework); además cierra el PR **completo** en vez de mergear parcialmente. Acepta interfaces observadas en caja negra, **no** internals decompilados.
- **✅ Verificado:** como **nada se mergeó**, **nada de nuestro material se incorporó** al upstream; los PR quedan como registro público de la discusión. Nuestros commits viven solo en el fork `user/OpenDJI` (ramas `contrib/*`) y en los worktrees locales.
- **Decisión estratégica de Felipe (2026-12-08):** **no publicar** ningún fork ni repo nuevo; **mantener todo interno** en `visualRea` (un solo repositorio, para no complicar el mantenimiento ni arriesgar un takedown). El nombre tentativo "wtfos3" queda reservado por si algún día se publica. **No** estamos infringiendo normas de desarrollo de software: el riesgo real de takedown sería subir **firmware DJI decompilado** o **binarios de the third-party framework**, y ambos se mantienen **fuera** de cualquier repo público.
- **Qué conservamos (valor real del ejercicio):** el Frente 3 (loader `ro.boot.json`/`self_lib` + instalador/reversor `g3_boot_json_install.py` + tests host) queda **completo y auditado** como entregable interno (ver fila Frente 3 arriba), con su runbook de hardware. Los Frentes 1/2/4 quedan como docs/código clean-room en sus worktrees.
- **Tarea derivada ✅ documentada:** *"tomar lo que nos sirva de OpenDJI"* — licencia MIT confirmada (`Copyright 2026 LAP87`), piezas útiles catalogadas y regla de vendorización (conservar `LICENSE`/`NOTICE`, `PROVENANCE.md`, marcar modificaciones) en el manifiesto [`OPENDJI_MIT_REUSE.md`](OPENDJI_MIT_REUSE.md). Clon solo-lectura en `REA-QWEN/work/ext/OpenDJI/` (ignorado); **nada vendorizado aún** — se hará al consumir una pieza concreta (primer candidato: `sdr/s2_sdr_daemon.c` del analógico). Matiz: el subárbol `mods/` sigue patrón de proyectos AGPL-3.0 (sin efecto mientras no publiquemos).
- **Pendiente de Felipe (acción externa, en espera):** redactar/enviar (o no) un mensaje interno a LAP87/@MacieGx agradeciendo la validación de offsets FW1600 y ofreciendo ayuda/descubrimientos "por aparte", dado que nuestro desarrollo es incompatible con su política. **No enviado** (acción hacia afuera; requiere "ok, publícalo" explícito).
- **Relevo abierto:** el **frente analógico** se documenta aparte en [`OPENDJI_HANDOFF_ANALOGICO.md`](OPENDJI_HANDOFF_ANALOGICO.md) (relevo a agente especialista).

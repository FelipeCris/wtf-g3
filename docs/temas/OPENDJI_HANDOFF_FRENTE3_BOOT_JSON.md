# HANDOFF — Frente 3 OpenDJI: loader vía `ro.boot.json` / `self_lib`

> **Emitido:** 2026-12-07 · **Por:** Claude Opus 5.5 (coordinador) · **Para:** el agente o proveedor
> que elija Felipe. El subagente asignado se detuvo antes de completar la tarea; es la segunda vez
> que ocurre con este tema.
> Bitácora madre: [`OPENDJI_ECOSISTEMA_G3_APORTES.md`](OPENDJI_ECOSISTEMA_G3_APORTES.md) (Paso 7).

## 1. Objetivo

Un PR independiente a `LAP87/OpenDJI` que permita a `libwtfg3_loader.so` (`mods/loader/loader.c`)
cargarse en DJI Goggles 3 (`e3t_zv902`, `01.00.1400` / `01.00.1600`) a través del mecanismo **stock**
`ro.boot.json` → JSON de GUI → entradas `self_lib`, en lugar de `LD_PRELOAD`. Incluye un instalador y
reversor seguro en el host.

## 2. Estado al relevo

- **Sin commits.** Rama `contrib/g3-ro-boot-json-loader`, creada desde `upstream/main` (`c140dbf`), en
  el worktree `REA-QWEN/work/opendji-wt-boot-json`.
- Sin bitácora: créala como `docs/temas/OPENDJI_FRENTE3_BOOT_JSON.md` y documenta ahí cada paso.
- Material ignorado (**no publicar**) en `opendji-wt-boot-json/analysis/`:
  - `frwk1600.so`, copia de `libduml_frwk.so` G3 `1600` (binario del fabricante);
  - `frwk1600.dis`, su desensamblado completo (16 MB);
  - un proyecto Ghidra vacío y `ghidra1600.log`.

  El subagente sospechaba que el parseo vive en `libduml_frwk.so`. Es una **🟡 hipótesis sin
  confirmar**.
- Borrador **no confiable** de Gemini en `REA-QWEN/work/opendji-pr-boot-json/mods/`: `loader.c` y
  `api.h` modificados, más un `loader_config.h` nuevo de 259 líneas. Haz diff contra el upstream y
  conserva solo lo que puedas justificar.
- Contexto ya publicado en el **PR #3**: `ro.boot.json` en `/vendor/default.prop` selecciona el JSON
  de la GUI, y `self_lib` se carga con `dlopen`. Nuestro `RE_BOOT_HOOK_THIRD-PARTY.md` describe el
  mecanismo, pero mezcla datos de the third-party framework: úsalo solo como pista y **re-verifica cada hecho en binarios
  stock**. No reutilices nombres de archivo, JSON ni `.so` de the third-party framework.

## 3. Fuentes

- G3 `1600`: `captures/full-dump-20261204-160932/`. Ojo: el dump tiene un **mod instalado**, así que
  `/vendor/default.prop` y los archivos extra pueden no ser stock.
- Baseline limpio: `snapshots/baseline-20261124/`.
- G3 `1400` OTA: `REA-QWEN/work/ota_rootfs/01.00.1400/` (`system_recon.img` y `vendor_recon.img` se
  leen con `7z e -so`).
- En OpenDJI: `findings/mods-and-ui/mod-framework-and-bionic.md`, `mods/README.md`,
  `mods/loader/test_host.sh`, `mods/host/install_mods.py`, `tools/root/` (push a `/vendor`) y
  `SECURITY.md`.

## 4. Entregables

1. **Especificación verificada en binarios stock** (1400 y 1600), con evidencia de binario +
   firmware + offset por cada afirmación:
   - qué binario y proceso parsea `ro.boot.json` y `self_lib`, y en qué momento del arranque;
   - semántica: orden de carga, reglas de ruta, comportamiento ante fallo;
   - contexto SELinux requerido;
   - si aplica la regla del *deadlock* bionic de `LD_PRELOAD`.
2. **Modo del loader** que funcione cargado por `self_lib`, conservando el marcador `DISABLED` y el
   *crash guard* `flock`. Tests en host y cross-compile NDK API 28 con `-Wall -Wextra` limpio.
3. **`tools/root/g3_boot_json_install.py`** (solo stdlib):
   - `--dry-run` por defecto;
   - `--apply` explícito, con precondiciones de dispositivo y firmware (*fail-closed*);
   - backup con hash de cada archivo tocado;
   - nunca escribir `/system`;
   - `/vendor` vuelve a `ro` de inmediato, con verificación por lectura;
   - `--revert` byte a byte;
   - `--selftest` offline sobre un árbol falso.
4. **Docs OpenDJI** según `findings/TEMPLATE.md` (PR #7): `FINDINGS_LOG.md`, `CHANGELOG.md`,
   `LEXICON.md`, más una sección de riesgos y recuperación (qué pasa si el `.so` falla al arrancar,
   kill switch, *revert*, vectores de *brick*). Estado ⚠️ con *Pending Hardware Checks*.
5. Borrador del PR en `REA-QWEN/work/opendji-wt-boot-json.PR.md`, publicado según §5.

## 5. Reglas

- `AGENTS.md` del repo G3: evidencia ✅/🟡/❌ y documentar cada paso en el momento.
- `CONTRIBUTING.md` de OpenDJI (PR #7; copia en `REA-QWEN/work/opendji-wt-dev-rules/`) y `SECURITY.md`.
- *Clean-room* (nada de the third-party framework).
- **Cero hardware.** El instalador **no se ejecuta** contra las gafas sin autorización explícita de
  Felipe.
- Commits atómicos en el worktree. Antes de cada uno, correr
  `python -I D:/repo/G3/REA-QWEN/work/opendji-wt-dev-rules/tools/dev/check_repo.py staged`, y escribir
  el mensaje en un archivo para usar `git commit -F`.
- Publicar:
  1. `git push -u origin contrib/g3-ro-boot-json-loader`;
  2. `gh pr create -R LAP87/OpenDJI --base main --head user:contrib/g3-ro-boot-json-loader --body-file <md>`;
  3. revisar antes el diff: sin rutas personales, sin "the third-party framework", sin binarios.
- Toolchain: NDK r25c en PATH (`aarch64-linux-android28-clang`, `llvm-objdump/readelf/nm`), Ghidra
  headless (`scripts/Invoke-GhidraHeadless.cmd`, ruta absoluta del `.cmd`) y Python 3.12 (`python -I`).

## 6. Prompt listo para pegar

```text
Trabajas en <REPO_ROOT> (DJI Goggles 3 propias de Felipe; aportes MIT a LAP87/OpenDJI).
Lee primero: AGENTS.md, docs/temas/OPENDJI_HANDOFF_FRENTE3_BOOT_JSON.md y
REA-QWEN/work/opendji-wt-dev-rules/CONTRIBUTING.md. Ejecuta el Frente 3 según §4 del handoff, en el
worktree REA-QWEN/work/opendji-wt-boot-json (rama contrib/g3-ro-boot-json-loader). Clean-room (nada
de the third-party framework), cero hardware, documenta cada hallazgo o fallo en docs/temas/OPENDJI_FRENTE3_BOOT_JSON.md en
el momento. Antes de publicar el PR, verifica tests y build y entrega un resumen ✅/⚠️/❌.
```

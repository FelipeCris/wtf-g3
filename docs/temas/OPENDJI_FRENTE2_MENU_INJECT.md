# OpenDJI Frente 2 — port de `menu-inject` a Goggles 3 (`e3t_zv902`) `01.00.1400` / `01.00.1600`

> Bitácora de trabajo (agente Claude Opus 5.5, subagente del coordinador). Todo es
> **análisis estático + host**; no se ha tocado hardware. Estado global: 🟡 (⚠️ en la
> nomenclatura OpenDJI) hasta prueba en gafas.

## Objetivo

Portar el mod OpenDJI `mods/mods/menu-inject` (hoy solo N3 `0900`, build `29024`) a
DJI Goggles 3 firmware `01.00.1400` (build `32055`) y `01.00.1600` (build `38460`), como
un PR independiente (`contrib/g3-menu-inject-support`, desde `upstream/main` de
LAP87/OpenDJI), con tablas por firmware elegidas en tiempo de ejecución y **fail-closed**
(firmware desconocido → el mod se desactiva y lo registra).

Reglas: clean-room (solo firmware stock DJI y código MIT de OpenDJI; nada de the third-party framework),
sin hardware, evidencia por afirmación (binario + firmware + offset).

## Fuentes (SHA-256 corto)

| Fuente | Ruta | SHA-256 (16) | Notas |
|---|---|---|---|
| `libew_gls.so` G3 `1600` (build `38460`) | `captures/full-dump-20261204-160932/system/lib64/libew_gls.so` | `3021cebd64993711` | Build ID GNU `54323da7526004b9e5c3d75d172539e5`; `build.prop` del mismo volcado: `ro.build.version.incremental=38460`, `ro.product.device=e3t_zv902` |
| `libew_gls.so` G3 `1400` (build `32055`) | `REA-QWEN/work/opendji-pr-menu-inject/tmp_ew_1400.so` | `47f03ef4cc7ad310` | Procedencia verificada: `7z e -so REA-QWEN/work/ota_rootfs/01.00.1400/system_recon.img lib64/libew_gls.so \| sha256sum` da el mismo hash. Build ID `3d91065cf9e5307d5c4bce6e5fd313ac`; `build.prop` del mismo `system_recon.img`: `incremental=32055`, `device=e3t_zv902` |
| `libewrte_gfx_soft.11.00.so` G3 `1600` | `captures/full-dump-20261204-160932/system/lib64/` | — | Exporta `EwNewStringAnsi`, `EwSignal`, `EwCastObject` (dependencia `DT_NEEDED` de `libew_gls.so`) |
| Mod original | worktree `REA-QWEN/work/opendji-wt-menu-inject/mods/mods/menu-inject/` (upstream `c140dbf`) | — | MIT |

N3 `0900`: **no hay binario N3 local** (`ota_rootfs/01.00.0900` es G3 `0900`, build
`21787`). Los offsets GOT N3 (`+0x6316bf0`, `+0x6319460`) no se pueden contrastar; el
camino N3 se deja intacto.

Herramientas: `llvm-readelf`/`llvm-objdump` (NDK r25c), scripts auxiliares en
`REA-QWEN/work/opendji-wt-menu-inject/analysis/mi/` (ignorado por git: `vmt.py` vuelca
un `__vmt_*` slot→reloc→símbolo, `raw.py` lee qwords por vaddr, `norm.py` normaliza
desensamblado quitando inmediatos dependientes de dirección).

## Pasos

1. **2026-12-07 — Lectura del mod.** `menu_inject.c` parchea slots 55 (Reload) y 57
   (Dismiss) de las vtables de objeto leídas en GOT N3; envuelve el data source
   (`menu + 73*8`) con vtable propia (slot 11 Size, 12 At), clona la fila 0 (256 B) y la
   acción (64 B), y tras el Reload original llama `CoreVerticalList_OnSetNoOfItems(self,0)`
   + slot 60 (Postreload).
2. **2026-12-07 — Símbolos G3.** `llvm-readelf --dyn-syms` (40 710 entradas): en G3 los
   descriptores de clase EW están **exportados** como `OBJECT GLOBAL` en `.data.rel.ro`
   (`__vmt_DuThemedControlsMainMenu`, `__vmt_DuThemedControlsMoreMenu`, …). No hace
   falta ningún offset GOT: se resuelven por `dlsym`.
3. **2026-12-07 — Slots por los despachadores virtuales** (`X__Method` = `ldr x8,[x0];
   ldr xN,[x8,#off]; br xN`), idénticos en 1400 y 1600.
4. **2026-12-07 — Volcado de las vtables** (`vmt.py` sobre relocs `R_AARCH64_ABS64`).
5. **2026-12-07 — Paridad 1400↔1600** de 15 funciones (desensamblado normalizado, hash).
6. **2026-12-07 — Layout de `MxBindableMenuItemData` / `MxBindableMenuItemActionValue`**
   (`__Init`, `CreateCopy`, `OnSetAction`) y del menú (`OnSetDataSource`, `Reload`,
   `AddItemFromData`).
7. **2026-12-07 — Identidad de firmware**: `build.prop` (incremental + device) + Build ID
   GNU de `libew_gls.so` leído en memoria.
8. **2026-12-07 — Código portado (WIP)**: tabla `MI_TARGETS` (N3 `0900` por GOT, sin
   cambios; G3 `1400`/`1600` por símbolos `__vmt_*` + verificación de bias, Build ID y
   slots stock 55/57/60 antes de escribir). Modo *strict* G3: clon exacto 152/48 B,
   plantilla tipada (`ew_is_a`), objeto del slot = clon de fila, sin
   `CoreVerticalList_OnSetNoOfItems`, solo menú principal, copia de vtable del data source
   por clase y con `vmt[+16]` = clase real (para que `EwCastObject` siga funcionando).
   Test host reescrito. Commit WIP sin compilar aún.
9. **2026-12-07 — ❌ build host con `gcc` msys/ucrt64**: `api.h` incluye `<dlfcn.h>`, que
   no existe en mingw → el test host necesita Linux (WSL) o clang con sysroot Linux.
   WSL Ubuntu presente pero **sin gcc** (no se instala nada).
10. **2026-12-07 — ✅ test host**: `clang --target=x86_64-linux-android28 -static` (NDK r25c)
    + ejecución en WSL2 x86_64 → `test_menu_inject: OK (gate, G3 identity, N3 legacy, G3
    strict, reload hook, command cycle)`. Mutación (reactivar el rebuild N3 en G3) →
    `Aborted` rc=134: el test detecta la regresión. Se eliminó `s_contains` (sin uso).
11. **2026-12-07 — ✅ cross-build NDK r25c API 28** (`aarch64-linux-android28-clang`,
    mismos flags que `mods/Makefile`/`build.sh`: `-O2 -Wall -Wextra -fPIC
    -fvisibility=hidden`; el Docker oficial usa r27c, no ejecutado): 0 warnings; ambos
    `.so` AArch64; `llvm-nm -D -u` solo `__cxa_*`, `__register_atfork` (+ `dlopen`/`dlsym`
    en la variante wtfg3), sin `memcpy`/`memset` implícitos; sin rutas personales embebidas.
    `build.sh` del mod con r25c en PATH también compila ambas variantes.
12. **2026-12-07 — Documentación OpenDJI**: nuevo `findings/mods-and-ui/g3-menu-inject.md`
    (estilo TEMPLATE de dev-rules, sin añadir el TEMPLATE para no apilar sobre PR #7),
    README/`mod.json` del mod (0.2.0), `mods/README.md`, `FINDINGS_LOG.md`,
    `findings/README.md`, `LEXICON.md`, `CHANGELOG.md` (Unreleased).
13. **2026-12-07 — Borrador de PR** en `REA-QWEN/work/opendji-wt-menu-inject.PR.md`.
    Sin push ni PR (lo hace el coordinador). El commit `wip:` puede squashearse.
14. **2026-12-07 — Seguimiento PR #9 (decisión de Felipe: solo G3 es nuestro).** El camino
    N3 `0900` vuelve a ser **idéntico en comportamiento a upstream `c140dbf`**: mismas
    funciones copiadas literalmente (`patch_ds`, `install_wrap`, `wrap_size`, `wrap_at`,
    `prepare_item`, `hook_reload`, `hook_dismiss`, globals `g_ds_vmt`…) y gate por subcadena.
    Las dos correcciones (vtable por clase de data source; fila contada solo cuando está
    lista) quedan **solo en G3** (`*_g3`). ✅ Prueba de equivalencia: comparación textual
    con `git show c140dbf` → 11 funciones IDENTICAL; `resolve_ew_got` difiere solo en el
    nombre y en el guard `g_resolve` (movido al llamador); `late_thread`/`common_init`/
    `refresh_vmts`/`patch_menu` solo añaden la selección de target y una línea de log
    `target N3 01.00.0900`. Test host con aserciones N3 = upstream (vtable compartida,
    clones 256/64, objeto del slot `&g_action_id`, +1 fila antes de estar lista,
    `set_noi` + Postreload extra, gate por subcadena acepta `290241`): OK. Mutación N3
    (`+1` eliminado) → `Aborted` rc=134. NDK r25c aarch64: 0 warnings.
15. **2026-12-07 — Docs del seguimiento**: `g3-menu-inject.md` §6 "Notes for N3
    maintainers (unverified, no code change)" (vtable compartida del data source y su
    recursión al re-envolver; fila contada antes de existir), CHANGELOG sin "fix for all
    targets", README del mod y borrador de PR (`opendji-wt-menu-inject.PR.md`) indican que
    el camino N3 es idéntico a upstream. Sin push ni edición del PR.

## Hallazgos

### ✅/🟡 estáticos (todos 🟡 respecto a hardware)

| # | Hecho | 1400 | 1600 | Método / evidencia |
|---|---|---|---|---|
| H1 | Slot 55 = Reload (`+440`) | `MxBindableAbstractMenu__Reload @0x7998f8`: `ldr x1,[x8,#440]` | `@0x73d2c8`: idem | objdump despachador |
| H2 | Slot 57 = Dismiss (`+456`) | `__Dismiss @0x780338` | `@0x76d7b4` | idem |
| H3 | Slot 60 = Postreload (`+480`) | `__Postreload @0x8ea994` | `@0x76d2a4` | idem |
| H4 | Data source slot 11 = Size (`+88`), 12 = At (`+96`) | `MxBindableAbstractMenuDataSource__Size @0x7164f8`, `__At @0x716164` | `@0x72df3c`, `@0x72dba8` | idem |
| H5 | Data source en `menu + 584` (`73*8`) | `MxBindableAbstractMenu_Reload @0x8ea638` | `@0x76cf30` (`ldr x8,[x19,#584]`), `OnSetDataSource @0x76cd90` (`str x20,[x19,#584]`) | objdump |
| H6 | `__vmt_DuThemedControlsMainMenu` | `0x69cd660` (568 B) | `0x6c2d7f0` (568 B) | dynsym |
| H7 | `__vmt_DuThemedControlsMoreMenu` | `0x69d72b8` (568 B) | `0x6c37620` (568 B) | dynsym |
| H8 | Main/More `[55]`=`MxBindableAbstractMenu_Reload`, `[57]`=`MxBindableAbstractMenu_Dismiss`, `[60]`=`MxBindableMenu_Postreload` | `0x8ea638` / `0x8eac98` / `0x8ec584` | `0x76cf30` / `0x76d5b4` / `0x76eeac` | relocs ABS64 en la vtable |
| H9 | Herencia: MainMenu → `DuThemedControlsMenu` → `MxBindableMenu` → `MxBindableAbstractMenu` → `MxViewGroup` → `CoreGroup` → `CoreRectView` → `CoreView` → `XObject` | = | = | `vmt[+16]` (ancestro) |
| H10 | Cabecera vtable EW: `+0` magic `"CLAS"`, `+8` nombre, `+16` ancestro, `+32` tamaño instancia (u32) | = | = | `raw.py`; `EwCastObject` (libewrte 11.00 `@0xff28`) recorre `obj->vmt`, luego `vmt+16` |
| H11 | `MxBindableMenuItemData` = 152 B: `+0` vmt, `+32` valor (acción), `+40`, `+48` (parámetro de vista: `AddItemFromData` lo pasa a `PreNewItem` (slot 61, `+488`; en `MxBindableMenu` es identidad `mov x0,x1` `@0x76d9c0`) y luego al `NewItem` del provider (`menu+592`, slot 11), y **reescribe** `+48` con el resultado), `+128` título (`XString`), `+136` subtítulo, `+144` tipo (u32) | = | `CreateCopy @0x76fd6c`, `__Init @0x76fd38` | objdump |
| H12 | `MxBindableMenuItemActionValue` = 48 B; `+32/+40` = `XSlot {obj, method}` | = | `OnSetAction @0x770034` (`stp x21,x19,[x20,#32]`) | objdump |
| H13 | `EwSignal(obj, method, sender)`: si `obj≠0` salta a `method(obj, sender)` | — | libewrte 11.00 `@0x13254` | objdump |
| H14 | Paridad: 15 funciones idénticas 1400↔1600 salvo inmediatos `adrp`/`:lo12:` | ✅ | ✅ | `norm.py` + md5 |
| H15 | Slots de la vtable rellenados por el linker dinámico (`R_AARCH64_ABS64` en `.data.rel.ro`, dentro de `GNU_RELRO`) → `mprotect` necesario; no dependen de "EW init" | = | RELRO `0x6b22ad0..0x6ce0000` | readelf -l / -r |
| H16 | Identidad: 1400 incremental `32055`, Build ID en vaddr `0x213228`; 1600 `38460`, Build ID en `0x218228` (primer `PT_LOAD` R, vaddr mín. `0x213000` / `0x218000`) | ✅ | ✅ | build.prop + readelf -n |

### ❌ / riesgos encontrados en el diseño N3 (acotados a G3)

- ❌ **`CoreVerticalList_OnSetNoOfItems(menu, 0)` es confusión de tipos en G3 1400/1600**
  (2026-12-07, estático): `MxBindableMenu` no hereda de `CoreVerticalList` (H9). La
  función escribe `+340` y `+64` del objeto y publica una señal de `CoreVerticalList`
  sobre él (`@0x729efc` 1600). Además el `Reload` stock ya termina en `br` al slot 60
  (Postreload) (`@0x76cfe4`). En G3 **no** se llama ni `set_noi` ni el Postreload extra.
- 🟡 **Objeto del slot de acción = `&g_action_id` (un `int`)**: el GC de EW escribe
  `obj+8` al marcar (`EwMarkSignals` `@0x12e9c` usa `+8` como enlace de marca). En G3 se
  usa el propio clon de la fila (`g_item`, cabecera EW válida) como objeto del slot.
  Hipótesis: no se ha observado el GC en vivo.
- 🟡 **Tabla de vtable compartida entre data sources de clases distintas**: si "main" y
  "more" recargan con data sources de clases distintas, el `g_ds_vmt` único mezcla
  métodos. Se cambia a una entrada por clase (máx. 4, fail-closed si se llena).
- 🟡 **Clonado de 256/64 B** lee más allá de objetos de 152/48 B en G3: se clonan los
  tamaños exactos de H11/H12 en G3.
- 🟡 **Plantilla = fila 0** sin comprobar tipo: en G3 se busca la primera fila cuyo objeto
  sea `MxBindableMenuItemData` (o subclase) y cuyo valor `+32` sea
  `MxBindableMenuItemActionValue` (o subclase); si no hay, no se inyecta.

## Commits

| Repo | Hash | Asunto |
|---|---|---|
| OpenDJI worktree `contrib/g3-menu-inject-support` | `f8159a5` | `wip(menu-inject): add per-firmware G3 1400/1600 targets (untested build)` |
| G3 | `7bb731b` | `docs(opendji): Frente 2 - bitacora menu-inject G3 (offsets 1400/1600 y WIP del port)` |
| OpenDJI worktree | `0981c3e` | `test(menu-inject): host test for the G3 targets and strict mode` |
| G3 | `d2b4771` | `docs(opendji): Frente 2 - test host y cross-build NDK de menu-inject G3` |
| OpenDJI worktree | `9c87d7d` | `research(mods): G3 1400/1600 libew_gls menu slot map and row layout` |
| OpenDJI worktree | `86bf69a` | `docs(mods): document menu-inject G3 1400/1600 targets and safety gates` |
| OpenDJI worktree | `f25804e` | `docs(findings): index the G3 menu-inject port (log, lexicon, changelog)` |
| G3 | `4f893b4` | `docs(opendji): Frente 2 - docs OpenDJI, borrador de PR y pendientes de hardware` |
| OpenDJI worktree | `93614c5` | `fix(menu-inject): keep the N3 0900 path behavior-identical to upstream` |
| G3 | `f4500fd` | `docs(opendji): Frente 2 - camino N3 identico a upstream (PR #9)` |
| OpenDJI worktree | `fc985c5` | `docs(mods): state N3 path is upstream-identical; add N3 maintainer notes` |

## Pendientes de hardware

Ninguno ejecutado (no autorizado en este frente). Orden sugerido, solo lectura primero:

1. Con `/data/local/tmp/wtfg3/menu-inject-on`, arrancar la UI y leer
   `/data/local/tmp/wtfg3/menu-inject.log`: debe aparecer `target G3 01.00.1x00`,
   `ew_bias=…`, `late vtable patch done`. `disabled: EW verification failed` = la
   comprobación de identidad rechazó el build (correcto si no es 1400/1600 stock).
2. Abrir el sidebar: fila **WTF-G3 / Mods** y `item ready`. Si sale
   `no action-row template`, el menú principal G3 no tiene filas con
   `MxBindableMenuItemActionValue` (🟡 hipótesis: los menús definidos por
   `MxMenuDefinitionMenuItem_LoadMenuItemData @0x7acc38` crean ActionValue).
3. Pulsar la fila: una línea por pulsación en `menu.cmd`.
4. Abrir/cerrar repetidamente y dejar varios minutos (ciclos de GC): sin cuelgues; filas
   stock intactas (valida la hipótesis del objeto del slot y del clon estático).
5. Quitar el flag o poner `DISABLED` y reiniciar la UI → sidebar stock.

## Limitaciones

- N3 `0900`: no hay binario local ni dispositivo; el camino N3 es idéntico a upstream
  (paso 14). Los dos posibles fallos N3 se documentan solo como texto.
- El test host oficial (`test_host.sh`, gcc Linux) no se ejecutó; se usó clang NDK
  x86_64 estático en WSL2. El build Docker r27c tampoco se ejecutó.
- No se determinó estáticamente qué filas tiene el menú principal G3 en ejecución.

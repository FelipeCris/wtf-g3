# `mod_menu_inject` — Iteración 2 en Goggles 3 fw `01.00.1600` (render + estabilidad de arranque)

- **Rama / worktree:** `feature/menu-inject-fix2-neon` (base `main` @ `c7ea0cd`)
- **Alcance:** `framework/mods/mods/menu-inject/*` + esta bitácora. Solo cambios acotados a **G3 `01.00.1600` (build `38460`)**; **N3 `01.00.0900`** y **G3 `01.00.1400`** se mantienen intactos.
- **Restricción:** investigación y verificación estática + pruebas host/cross-compile (sin acceso a hardware físico en esta sesión).

## Contexto (evidencia de la última prueba HW en fw1600)

En la iteración 1 (`docs/temas/MENU_INJECT_FIX_FW1600.md`), el arranque superviviente en `01.00.1600` completó la secuencia de `Reload` en `menu-inject.log`:

```text
Reload hook entered -> data source located -> construct action -> construct item
-> construct title and subtitle -> item ready -> data source wrapped
-> call stock Reload -> wrapped Size=0x6 -> item supplied at index 0
-> data source restored -> item inserted by stock Reload -> stock Reload returned
```

Sin embargo, quedaron **dos fallos** en HW:

1. **Estabilidad de arranque:** `dji_glasses` crashea 2 veces al iniciar (`loader.log`: `crashes=1`, `crashes=2`) antes de estabilizar en el tercer intento (mientras `mod_probe.so` arrancaba con 0 crashes en `docs/temas/SESION_HW_LOADER_20261209.md`).
2. **Render ausente:** la fila `"WTF-G3"` no aparece en el sidebar izquierdo aunque el log reporte `wrapped Size=0x6`, `item supplied at index 0` e `item inserted by stock Reload`.

---

## Hallazgos de ingeniería inversa estática (fw `01.00.1600`)

Binarios locales auditados (solo lectura):
- `captures/full-dump-20261204-160932/system/bin/dji_glasses`
- `captures/full-dump-20261204-160932/system/lib64/libew_gls.so` (GNU Build ID `54323da7526004b9e5c3d75d172539e5`)
- `captures/full-dump-20261204-160932/system/lib64/libewrte_gfx_soft.11.00.so`

### 1. Estabilidad de arranque y ciclo de vida EW (`dji_glasses` + `libew_gls.so`)

- ✅ **Confirmado:** `libew_gls.so` es una dependencia directa `DT_NEEDED` de `dji_glasses` (mapeada desde `t = 0`), no se carga tarde con `dlopen`. En consecuencia, `late_thread` en `menu_inject.c` resolvía los símbolos en el primer tick (`250 ms` tras `wtfg3_init`, ~`5.25 s` de proceso) y parcheaba `__vmt_DuThemedControlsMainMenu[55]` inmediatamente, **sin comprobar si `ew_gui_start()`, `EwGuiInit()`, `EwViewPortSoftInit()`, `MwCtxInit()` o el bucle principal de EW habían terminado de inicializar**.
- ✅ **Confirmado:** anclas de disponibilidad reales del runtime EW en `libew_gls.so` (build ID `54323da7526004b9e5c3d75d172539e5`):
  - `ew_handle` (símbolo exportado en `.bss`, VA `0x6ce4008`, 8 bytes): es `NULL` hasta `EwGuiInit(&ew_handle)` (`0x968ffc`), que asigna el contexto de 168 B (`*ew_handle = ctx`, con `ctx[0] = NULL`) e inicializa el heap EW (`EwInitHeap`, `EwAddHeapMemoryPool`).
  - `EwGuiRun` (`0x968534`) lanza `EwGuiThread` (`0x9685f0`), que ejecuta `EwViewPortSoftInit(ctx)` (`0x967f8c`, crea `DuFPVApplication` y escribe **`ctx[0] = root`**), llama a `MwCtxInit` (`ctx[+136]`), y guarda el timestamp de arranque en **`VA 0x6ce3ff0`** (`uint64_t`, `duss_osal_get_boot_time`) justo al entrar al bucle de eventos EW.
  - `EwGuiGetRootObject(ctx)` (`0x9691a4`) consulta directamente `*(void **)ctx != NULL`.
- ❌ **Descartado:** usar `VA 0x6ce3fe8` como bandera permanente de "bucle activo"; la desensamblación de `EwGuiThread` en `0x968c90` demostró que es un flag transitorio (`force_redraw`) que se pone a `0` en cada fotograma.
- ✅ **Confirmado:** `common_init()` creaba `late_thread` como hilo joinable sin `pthread_detach`, y `hook_reload_1600()` no usaba exclusión atómica de reentrada ni verificaba disponibilidad de EW antes de asignar objetos EW.
- ✅ **Confirmado:** la página `0x6c2d000..0x6c2dfff` (que contiene `__vmt_DuThemedControlsMainMenu @ 0x6c2d7f0`, slot 55 en `0x6c2d9a8`) está en `.data.rel.ro` (`GNU_RELRO` termina en `0x6ce0000`) y solo contiene tablas `__vmt_DuThemedControls*` de solo lectura.

### 2. Pipeline de `Reload` y renderizado de filas (`libew_gls.so` + `libewrte_gfx_soft.11.00.so`)

- ✅ **Confirmado (descarta restauración prematura):** `MxBindableAbstractMenu_Reload` (`0x76cf30`) ejecuta de forma **síncrona** todo el bucle `i = 0 .. ds->Size()-1` -> `ds->At(i)` -> `MxBindableAbstractMenu_AddItemFromData` (`0x76d01c`) -> `DuThemedControlsMainMenuItemProvider_NewItem` (`0x7cf150`, instancia `DuThemedControlsIconTextMenuItem`, VMT `__vmt_DuThemedControlsIconTextMenuItem @ 0x6c2de98`) -> `DuThemedControlsIconTextMenuItem_InitializeWithData` (`0x7cf304`) -> `MxBindableMenu_AddItem` (`0x76f04c` -> `CoreGroup__AddBehind(menu, view, menu+2936)`) -> tail-call `MxBindableMenu_Postreload` (`0x76eeac`). Ningún otro método de `DuThemedControlsMainMenu` consulta `ds->Size()` ni `ds->At()` tras retornar `Reload`.
- ❌ **Descartado (no hay piso de índice ni GC mid-Reload):**
  - `wrapped Size=0x6` corresponde a 5 filas stock + 1 fila inyectada (`n + 1`), con desplazamiento `index - 1` en `wrap_at_1600` (no pisa la fila stock 0).
  - `EwImmediateReclaimMemory` (`libewrte_gfx_soft.11.00.so @ 0xe704`) es un stub que retorna `0`; el GC solo corre en `EwGuiThread` vía `EwReclaimMemory` (`0x10110`) fuera de `Reload`.
- ✅ **Confirmado (discrepancias concretas frente a una fila stock `Action4`):**
  1. **Icono ausente (`item[+40] == NULL`):** en `DuMenuItemsItemCollection_MenuItemDataByEnum` (`0x90fe00`, caso 0 `Status` -> `Action4 @ 0x7aebcc`), toda fila del sidebar izquierdo rellena `ITEM_ICON (+40)` con un `ResourcesBitmap*` de 3 fotogramas (normal/foco/deshabilitado). `DuThemedControlsIconTextMenuItem_InitializeWithData` (`0x7cf31c..0x7cf32c`) enlaza `[item + 40]` en `ViewsImage` (`view + 2256`, `ViewsImage.Bitmap` en `+104` -> `view + 2360`) y `DuThemedControlsIconTextMenuItem_UpdateViewState` (`0x7cf28c`) cambia su frame según foco. Dejar `ITEM_ICON = NULL` deja en blanco la mitad superior (`64×64`) del mosaico `212×152`.
  2. **Tipo de ítem (`item[+144]`):** las filas de acción stock usan `Type = 1` (`uint32_t` en `+144`), mientras la iteración 1 lo dejaba en `0`. Aunque `MxBindableAbstractMenu_AddItemFromData` (`0x76d050..0x76d070`) trata ambos fuera de la máscara `{7, 10, 22}`, igualar `Type = 1` alinea el objeto con `Action4`.
- 🟡 **Hipótesis a desambiguar con instrumentación en el próximo arranque HW:**
  - `CoreOutline` (`menu + 2768`, `Formation = TopToBottom`, `Space = 24` cuando `IsMoreMenuSupported` es cierto, `Bounds = (0, 22, 212, 902)` -> altura `880 px`) alberga exactamente 5 mosaicos stock (`5×152 + 4×24 = 856 px <= 880 px`). Con 6 mosaicos (`1032 px > 880 px`), si `MxBindableMenu_Postreload` (`0x76eeac`) enfoca un índice distinto de 0 (`menu + 5496` `defaultFocusIndex` o `menu + 152` `Focus`) y desplaza el scroll, o si el primer `Reload` ocurre en una instancia previa/oculta del menú, la fila 0 podría quedar fuera del viewport o en otra instancia.
  - Offsets verificados en `libew_gls.so` para inspección segura post-`Reload` sin símbolos extra:
    - `menu + 152`: `CoreGroup.Focus` (`0x76ef40`)
    - `menu + 2768`: `CoreOutline` (`0x76eee4`, `0x7ceb14`); `menu + 2800` = `CoreOutline.next` (`CoreOutline_CountViews @ 0x728834`, `CoreOutline_GetViewAtIndex @ 0x728804`)
    - `menu + 5496`: `defaultFocusIndex` (`0x76eed8`)
    - `view + 32`: `CoreView.next`; `view + 64`: `CoreView.viewState` (bit 9 `0x200` = límite outline, bit 10 `0x400` = `Embedded`, bit 0 `0x1` = `Visible`, bit 4 `0x10` = `Enabled`)
    - `view + 2232`: `MxBindableMenuItem.Caption` (`MxBindableMenuItem_OnSetCaption @ 0x7705fc`)
    - `view + 2360`: `ViewsImage.Bitmap` (`2256 + 104`, `ViewsImage_OnSetBitmap @ 0x78a258`)

---

## Plan de corrección (Iteración 2, estrictamente acotado a fw1600)

1. **Estabilidad / race de arranque (fw1600):**
   - Resolver `pthread_detach` (opcional, libc bionic) y desacoplar `late_thread` al lanzarlo.
   - En `late_thread` (rama fw1600): tras verificar símbolos/build-ID/slots, esperar a que `ew_gui_ready_1600()` sea verdadero (`*ew_handle != NULL`, `(*ew_handle)->root != NULL`, `*ew_loop_ts != 0`) y sostener una ventana de estabilización de `1000 ms` (4 ticks consecutivos de `250 ms`) antes de llamar a `patch_reload_1600()`. Fail-closed en timeout.
   - En `hook_reload_1600`: guardas atómicas (`noinline, target("no-outline-atomics")` para evitar imports `getauxval`/LSE) de reentrada/concurrencia (`in_reload`), `disabled` y comprobación de `ew_gui_ready_1600()` antes de inyectar (si EW no está listo, ejecuta solo `Reload` stock sin deshabilitar permanentemente).
2. **Renderizado de fila `"WTF-G3"` (fw1600):**
   - Antes de envolver `source`, validar `stock_size` (`0 <= n < 256`) y tomar prestado un `ResourcesBitmap*` (`ITEM_ICON`) de la primera fila stock `MxBindableMenuItemData` con icono no nulo (fail-open a `0` si ninguna tiene icono).
   - Asignar `*(uint32_t *)((char *)item + 144) = 1U` (`Type = 1`, igual que `Action4`).
   - Validar el puntero devuelto por `g_new_str(...)` antes de pasarlo a `EwShareString(...)`.
3. **Instrumentación y diagnóstico en `menu-inject.log` (fw1600):**
   - Syscalls aarch64 directas `__NR_getpid` (172) y `__NR_clock_gettime` (113, `CLOCK_MONOTONIC`) sin nuevos imports libc.
   - Registrar `pid`, `ms`, `reload_seq`, punteros (`menu`, `ds`, `item`, `action`, `icon`), `stock_size` vs `wrapped Size`, conteos de llamadas `Size`/`At` y máximo índice pedido.
   - Inspección read-only post-`Reload` de `CoreOutline` (con validación previa del tamaño de instancia de `DuThemedControlsMainMenu >= 5504` y tope de 64 nodos): `menu_focus`, `def_focus`, `outline_views`, `view0`, `view0_cls`, `view0_state`, `view0_vmt_match`, `view0_caption`, `view0_bitmap`.
4. **Verificación:**
   - Tests host ampliados en `test_menu_inject.c` (icono prestado + `Type=1`, gate de disponibilidad EW, reentrada atómica, inspección `CoreOutline`, y regresión N3 + G3 1400).
   - `test_contract.py` (PLFC1) y compilación NDK r25c aarch64 bionic (`mod_menu_inject.so` con `-DWTF-G3_LOADER` y `menu_inject_n3mods.so` sin él) con `-Wall -Wextra -Werror` + auditoría de imports ELF (`llvm-nm -D`).

---

## Resultados de compilación y pruebas

- ✅ **Compilación NDK r25c (`aarch64-linux-android28-clang -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -shared`):**
  - `mod_menu_inject.so` (`-DWTF-G3_LOADER`): **0 warnings, 0 errors**, ELF64 AArch64 DYN.
    - Imports dinámicos (`llvm-nm -D`): únicamente `__cxa_atexit@LIBC`, `__cxa_finalize@LIBC`, `__register_atfork@LIBC`, `dlopen@LIBC`, `dlsym@LIBC` (cero `getauxval`, `memcpy`, `memset`, `pthread_*`, `clock_gettime`, `getpid`).
    - Exports: `wtfg3_mod_entry`, `natartos_mod_init`, `natartos_mod_register`.
    - SHA-256 (compilación local de verificación): `3C83B94199B50C1B9C7D132B5A8ACCEF602F0CA19429A1219CBBB44D00DBCB74`.
  - `menu_inject_n3mods.so` (sin `-DWTF-G3_LOADER`): **0 warnings, 0 errors**, ELF64 AArch64 DYN.
    - Imports dinámicos (`llvm-nm -D`): únicamente `__cxa_atexit@LIBC`, `__cxa_finalize@LIBC`, `__register_atfork@LIBC` (cero `dlopen`/`dlsym` ni helpers LSE).
    - Exports: `natartos_mod_init`, `natartos_mod_register`.
    - SHA-256 (compilación local de verificación): `D18EB6C36BBD7BFE73FCA64FD97CD970763C075405B4C01244E7A3DB12BB6285`.
- ✅ **Contrato PLFC1 (`python framework/mods/mods/menu-inject/test_contract.py`):**
  - `test_contract: OK (PLFC1 format, ABI anchor CoreRoot_InvalidateArea, 9 exports, ownership + code<->contract drift check)` (`pthread_detach` listado en `NON_G3` como símbolo opcional de bionic libc).
- ✅ **Suite host Linux (`test_host.sh` vía WSL):**
  - `test_menu_inject: OK (gate, G3 identity, N3 legacy, G3 1400, fw1600 scoped Reload, command cycle)`.
- ✅ **Suite host con ASan + UBSan (`cc -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined` vía WSL):**
  - `test_menu_inject: OK` sin fugas, accesos fuera de límites ni UB (incluyendo el recorrido de `CoreOutline` sobre un mock completo de `5584` bytes de `DuThemedControlsMainMenu`).
- 🟡 **Pendiente de verificación en hardware físico (fw `01.00.1600`):** confirmar 0 crashes en `loader.log` y aparición de la fila `"WTF-G3"` en el sidebar izquierdo.

## Qué esperar en `menu-inject.log` en el próximo arranque HW (fw1600)

1. **Inicio y espera de EW GUI (sin tocar `vmt[55]` durante arranque temprano):**
   - `target G3 01.00.1600` -> `fw1600 init pid=0x...` -> `fw1600 init ms=0x...` -> `late thread started`
   - Si EW aún no entró al bucle principal: `fw1600 waiting for EW GUI ready pid=0x...` / `fw1600 waiting ms=0x...`
   - Al quedar listo EW: `fw1600 EW GUI ready pid=0x...`, `fw1600 ew_ctx=0x...`, `fw1600 ew_root=0x...`, `fw1600 ew_loop_ts=0x...`
   - Tras `1000 ms` de estabilización (`4 × 250 ms`): `fw1600 Reload patched ms=0x...` -> `fw1600 Reload slot patched (55)` -> `late vtable patch done`
2. **Al abrir/recargar el menú principal (`hook_reload_1600`):**
   - `fw1600 Reload hook entered`, `reload_seq=0x1`, `pid`, `ms`, `menu`, `ds`, `stock_size=0x5` (esperado en sidebar stock), `item`, `action`, `icon` (no nulo si se tomó prestado de una fila stock), `title` (puntero `XString` compartido).
   - `fw1600 data source wrapped` -> `fw1600 call stock Reload` -> `fw1600 wrapped Size=0x6` -> `fw1600 item supplied at index 0` -> `fw1600 data source restored`.
   - `fw1600 post size_calls=0x...`, `post at_calls=0x6`, `post at_max_idx=0x5`, `fw1600 item inserted by stock Reload`.
   - **Diagnóstico de `CoreOutline` (desambigua cualquier problema visual restante):**
     - `post outline_views=0x6` (confirma que los 6 mosaicos están efectivamente enlazados en `CoreOutline`).
     - `post view0=0x...`, `post view0_vmt_match=0x1`, `post view0_state=0x...` (bits `0x1` Visible, `0x10` Enabled, `0x400` Embedded).
     - `post view0_caption=0x...` (debe coincidir con `fw1600 title=0x...`) y `post view0_bitmap=0x...` (debe coincidir con `fw1600 icon=0x...`).
     - `post menu_focus=0x...` y `post def_focus=0x...` (permite comprobar si el foco/scroll quedó en `view0` o desplazado hacia abajo por el desbordamiento `1032 px > 880 px`).

## Commits

| Hash | Asunto |
|---|---|
| `c38ecef` | `docs(menu-inject): log static RE findings for fw1600 iteration 2` |
| `baf87dc` | `fix(menu-inject): harden fw1600 readiness/reentrancy, match Action4 icon+type, log post-Reload outline` |
| `308e015` | `test(menu-inject): cover fw1600 readiness, reentrancy, icon/type and outline walk` |
| *(este commit)* | `docs(menu-inject): record iteration 2 build, ABI and test verification` |

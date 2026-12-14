# Panel de control G3 — contenido VISIBLE (vistas EW reales)

> **Fecha:** 2026-12-10 · **Objetivo:** `e3t_zv902` (DJI Goggles 3, Android 9 aarch64, fw `01.00.1600` build `38460` y `01.00.1400` build `32055`)
> **Rama:** `worktree-agent-aa172ca4f22e36c26` (worktree desde `main`) · **Tipo:** implementación + análisis estático de solo lectura (sin hardware)
> **Nivel de certeza:** `✅ Confirmado` (ruta/símbolo/offset) · `🟡 Hipótesis/Parcial` · `❌ Descartado`

Frente propio. **No** edito `CONTROL_PANEL_IMPL_SOL.md` (es de otro frente).

## 0. Objetivo

Hoy `control-panel` adjunta un `CoreGroup` **vacío** por el borde derecho: en gafas no se ve
nada. Hay que darle contenido dibujado real (un `ViewsRectangle` de fondo semiopaco + un
`ViewsBorder` + un `ViewsText` con el título "Panel"), con los constructores de `nw_api` del
`libew_gls.so` stock, gated por Build ID, `default:false`, y fail-safe si falta cualquier símbolo.

## 1. Evidencia estática — símbolos y ABI (build 38460) `✅`

Procedencia: `captures/full-dump-20261204-160932/system/lib64/{libew_gls.so,libewrte_gfx_soft.11.00.so}`
(solo lectura). Herramientas NDK r25c: `llvm-nm -D`, `llvm-readelf`, `llvm-objdump` (AArch64).
`libew_gls.so` sha256 = `3021cebd64993711a922647afed2b0694c74db0004bef6a7e3e8804cfb9cff61` (CONTROL_PANEL_RE.md).

Todos los constructores y setters de vista son **exports dinámicos** de `libew_gls.so`
(`dlsym` los resuelve, igual que el código ya resuelve `CoreGroup_Add`):

| Símbolo (vaddr en `libew_gls.so` 38460) | Rol | ABI confirmada por desensamblado |
| --- | --- | --- |
| `__vmt_CoreGroup` `0x6b2eaa8` (D) | clase grupo | `EwNewObjectIndirect(vmt,0)` |
| `__vmt_ViewsRectangle` `0x6c1b0a8` (D) | clase rect | idem |
| `__vmt_ViewsBorder` `0x6c1b158` (D) | clase borde | idem |
| `__vmt_ViewsText` `0x6c1b468` (D) | clase texto | idem |
| `__vmt_ResourcesFont` `0x6c28780` (D) | clase fuente | 2º arg de `EwGetAutoObject` |
| `DuFontPlainFontSize32` `0x6c4bc58` (D, 24 B) | auto-objeto fuente | 1º arg de `EwGetAutoObject` |
| `CoreGroup_Add` `0x723924` (T) | añadir hijo | `add(group, view, order=0)` |
| `CoreRectView__OnSetBounds` `0x71fe20` (T) | bounds (virtual→`CoreGroup_OnSetBounds 0x720610`) | `bounds(view, XRect{x1,y1,x2,y2})` |
| `ViewsRectangle_OnSetColor` `0x788e6c` (T) | color | `(view, XColor u32)` |
| `ViewsBorder_OnSetColor` `0x788d58` (T) | color borde | `(view, XColor u32)` |
| `ViewsBorder_OnSetWidth` `0x789010` (T) | grosor | `(view, XInt32)` clamp ≥0 (`bic w9,w1,w1,asr#31`) |
| `ViewsText_OnSetColor` `0x78da70` (T) | color texto | `(view, XColor u32)` → `str w,[x+200]` |
| `ViewsText_OnSetFont` `0x78da10` (T) | fuente | `(view, ResourcesFont*)` → `str x1,[x+104]` |
| `ViewsText_OnSetString` `0x78d9a0` (T) | texto | `(view, XString)` → `EwShareString`, `[x+128]` |

En el runtime `libewrte_gfx_soft.11.00.so` (build-id ya gated por el loader
`f1662405458f0826d78484cade290068`):

| Símbolo | vaddr | Rol |
| --- | --- | --- |
| `EwNewObjectIndirect` `0xfac8` (T) | crea+`__Init` el objeto EW desde su vmt |
| `EwGetAutoObject` `0xfda4` (T) | instancia perezosa del auto-objeto fuente |
| `EwNewStringAnsi` `0x14ad0` (T) | `const char*` → `XString` |
| `EwLockObject`/`EwUnlockObject` `0xffb0`/`0x10074` | anclaje GC (ya usados) |

**Patrón de creación `✅`** (idéntico al `nw_create @ 0x34c58` del framework de terceros en
`libgoggles_ui.so`, verificado por desensamblado): `obj = EwNewObjectIndirect(vmt, 0)` y luego
`CoreGroup_Add(parent, obj, 0)`.

**Patrón de fuente `✅`** (idéntico al `nw_set_font @ 0x3524c` de terceros): el objeto fuente se
obtiene con `font = EwGetAutoObject(&DuFontPlainFontSize32, __vmt_ResourcesFont)` y se aplica con
`ViewsText_OnSetFont(text, font)`. `nw_set_font` resuelve por **nombre** exactamente
`DuFontPlainFontSize{22,24,26FullRange,32,40,64}`, `EwGetAutoObject`, `__vmt_ResourcesFont` y
`ViewsText_OnSetFont` (strings en el `.dynstr` de `libgoggles_ui.so`), lo que confirma la firma.

**Sistema de coordenadas de los hijos `✅`.** Desensamblado de `CoreGroup_OnSetBounds @ 0x720610`:
cuando **solo cambia la posición** del grupo (mismo tamaño, `EwCompPoint` de los tamaños == 0) NO
reposiciona los hijos uno a uno; solo llama a `CoreRectView_OnSetBounds` base. Por tanto los hijos
viven en el **sistema de coordenadas local del grupo** (origen 0,0 en su esquina superior izquierda)
y siguen al grupo cuando éste desliza. Conclusión: el contenido se posiciona en coordenadas locales
`{0,0,ancho,alto}`, no absolutas. (Cuando el tamaño cambia sí recorre hijos para re-formatear.)

**XColor `✅`:** `ViewsText_OnSetColor` guarda un `u32` (`str w20,[x+200]`); `EwCompColor` compara
32 bits. Formato EW por defecto RGBA8888 (byte0=R…byte3=A); `THIRDPARTY_DRAW_PATH_RE.md` §3.2 anota
`OnSetColor(...,0x00000000)` como `A=0,R=0,G=0,B=0`. Uso: fondo `0xd82c201a` (dark slate ~85%
alfa), borde `0xffffc83a` (cian opaco), texto `0xffffffff` (blanco opaco).

## 2. Build 32055 (fw 1400) `🟡`

El gate del mod ya admite 32055 con Build IDs propios (`control_panel`/`ew_panel_ew.c`). Los nombres
de export de vista son estables entre builds EW del mismo `libew_gls`; pendiente de reconfirmar los
vaddr exactos en el `libew_gls.so` de 1400 (vive en la imagen ext4 `REA-QWEN/work/ota_rootfs/...`).
El gate por Build ID + `dlsym` por nombre hace el código seguro: si un símbolo falta, no adjunta.

## 3. Conmutación (cómo abrir/cerrar)

- **Natural (ya existente):** EW `208` abre (tras `stock_closed_250`), `201` (Back) cierra.
- **Forzado para la prueba (nuevo):** flag `/data/local/tmp/wtfg3/control-panel-open`. Si existe al
  iniciar, el mod abre el panel en el primer frame en que el drawer stock lleva ≥250 ms cerrado
  (mismo gate que la tecla `208`), una sola vez por sesión (no re-abre tras Back). Back `201` cierra.

## 4. Implementación `✅`

Archivos: `framework/mods/mods/control-panel/{control_panel.c,control_panel_runtime.c,
control_panel_runtime.h,mod.json,test_control_panel.c}` y la capa compartida
`framework/mods/{ew_panel_ew.c,ew_panel_ew.h}`.

- ✅ **Bindings nuevos en `wtfg3_bind`** (`control_panel.c`): resuelve por nombre, con `dlsym`
  gated por Build ID, las clases `__vmt_ViewsRectangle/ViewsBorder/ViewsText/ResourcesFont`, el
  auto-objeto `DuFontPlainFontSize32`, el runtime `EwGetAutoObject`/`EwNewStringAnsi`, y los setters
  `ViewsRectangle_OnSetColor`, `ViewsBorder_OnSetColor/_OnSetWidth`,
  `ViewsText_OnSetColor/_OnSetFont/_OnSetString`. Si **cualquiera** falta, `wtfg3_bind` devuelve
  `false` → el mod se desactiva en `init` y **no toca nada** (fail-safe).
- ✅ **Contenido (`wtfg3_fill`)**: dentro del `CoreGroup` ya adjunto y en estado modal, crea en
  coordenadas locales `{0,0,w,h}`:
  1. `ViewsRectangle` fondo (`0xd82c201a`, dark slate ~85% alfa);
  2. `ViewsBorder` marco (`0xffffc83a` cian, grosor 3 px);
  3. `ViewsText` título "Panel" (fuente `DuFontPlainFontSize32` vía
     `EwGetAutoObject(&DuFontPlainFontSize32, __vmt_ResourcesFont)`, color blanco `0xffffffff`,
     bounds `{28,28,w-28,76}`).
  Cada vista se crea con `EwNewObjectIndirect(vmt,0)`, se **bloquea** (`EwLockObject`) para
  sobrevivir el hueco hasta `CoreGroup_Add(group,view,0)`, y se **desbloquea** después (el grupo
  ya bloqueado la retiene por alcanzabilidad GC). Si una vista/fuente/cadena falla, `wtfg3_fill`
  devuelve `false`.
- ✅ **Fail-safe de construcción**: si `wtfg3_fill` falla, `wtfg3_create` llama `wtfg3_destroy`
  (sale de modal, quita el grupo de la raíz, suelta locks) y registra `panel content build failed,
  detached`; no se dibuja basura ni se arriesga la UI.
- ✅ **Ciclo de vida/foco**: sin cambios al contrato existente. El contenido se crea **una vez** al
  abrir; `CoreRoot_BeginModal` toma el foco; `CoreRoot_EndModal` lo restaura; al cerrar/cambiar de
  raíz/apagar el GUI (`EwDoneViewport`) se quita el grupo y el subárbol entero se libera con él
  (no hay locks colgando: verificado en host). No se bloquea el hilo GUI: solo llamadas EW directas.
- ✅ **Coordenadas locales**: el contenido en `{0,0,w,h}` desliza con el grupo porque
  `CoreGroup_OnSetBounds` con cambio de posición no reposiciona hijos (§1). Verificado en host:
  tras animar a abierto, los 3 hijos siguen presentes y la geometría del grupo es la esperada.

### Conmutación (cómo se prueba)

- **Tecla** (natural, ya existía): EW `208` abre tras `stock_closed_250`; `201` (Back) cierra.
- **Flag forzado** (nuevo, opt-in): `/data/local/tmp/wtfg3/control-panel-open`. Si existe al iniciar,
  `wtfg3_frame` abre el panel en el primer frame con el drawer stock ≥250 ms cerrado (mismo gate que
  `208`, vía `wtfg3_ew_panel_stock_state()`), **una sola vez** por sesión (latch `wtfg3_forced`): tras
  Back no se reabre. Sirve para ver el panel sin acertar el gesto del 5D. Back `201` lo cierra.

## 5. Verificación en host (cifras reales) `✅`

- `sh framework/mods/mods/control-panel/test_host.sh` (WSL, cc 15.2): **19/19 grupos PASS**.
- `SANITIZE=1 sh ...test_host.sh` (ASan+UBSan, WSL): **19/19 PASS**.
- Grupo nuevo de `control-panel`: `PASS: EW views built, local geometry, fail-safe, release,
  force-open`. Cubre: símbolo ausente desactiva el mod (`CoreRoot_EndModal`, `ViewsText_OnSetFont`,
  `DuFontPlainFontSize32`); fallo de asignación de grupo y de cada vista hija y de fuente/cadena
  (5 fail-safes, cada uno desadjunta y no deja locks); apertura limpia con los 3 hijos, geometría
  local para dos raíces (`1920×1080`→`620×1080`; `440×460`), colores/fuente/cadena; supervivencia
  del contenido tras animar; Back; cambio de raíz; teardown; y la apertura forzada por flag con su
  gate y su latch. Contadores reales: 10 adjuntos, 10 desadjuntos, 5 adjuntos exitosos registrados.
- **Build NDK r25c** (`aarch64-linux-android28-clang`, `-Wall -Wextra -Werror`): `control-panel` y
  `panel-keydiag` compilan limpio. `llvm-readelf`: ELF64 AArch64, único export dinámico
  `wtfg3_mod_entry` en ambos, `NEEDED` = `libdl/liblog/libc`, sin símbolos `GLIBC_*`.

## 6. Prueba en gafas (para el humano) — NO ejecutada aquí

Unidad: 2.ª G3 (fw `01.00.1600`, build `38460`). PowerShell **como Administrador**. Harness
`framework/install/Test-LoaderOnHardware.ps1`. Rutas con `<REPO_ROOT>\...` (no el worktree).

1. **Compilar** (si hace falta):
   `NDK_CC=C:\Android\ndk\android-ndk-r25c\...\aarch64-linux-android28-clang.cmd`
   `sh framework/mods/mods/control-panel/build.sh` → `framework/mods/build/mod_control_panel.so`.
2. **Desplegar + reinicio físico** (abre ADB, pone permissive, instala loader, empuja el mod y los
   dos flags, y pide reinicio):
   `...\Test-LoaderOnHardware.ps1 -Phase preboot -Mods <REPO_ROOT>\framework\mods\build\mod_control_panel.so -Flags control-panel-on,control-panel-open`
   (El flag `control-panel-open` fuerza la apertura automática; si prefieres probar el gesto,
   omítelo y usa el 5D para producir EW `208`.) **Reinicia físicamente** la gafa cuando lo pida.
3. **Verificar** (post-reboot: reactiva ADB+permissive y vuelca logs):
   `...\Test-LoaderOnHardware.ps1 -Phase verify`
   Luego `adb shell cat /data/local/tmp/wtfg3/control-panel.log`.
4. **Qué debe verse en la gafa:** con `control-panel-open`, unos ~14 s tras el arranque (cuando el
   drawer stock lleva ≥250 ms cerrado) **entra desde el borde derecho un panel propio**: rectángulo
   de fondo oscuro semiopaco, marco cian y el título "Panel" arriba a la izquierda, ocupando la
   franja derecha (≈620 px) de alto completo; la **UI DJI stock queda a la izquierda**. Pulsar
   **Back (5D)** → el panel **sale hacia la derecha y se cierra**, y la **navegación stock sigue**
   respondiendo (foco restaurado). Con solo `control-panel-on` (sin el flag), el panel abre al
   gesto del 5D que produzca `208`.
5. **Líneas esperadas en `control-panel.log`** (fw 1600):
   ```text
   [<ms>] I start: control-panel v0.1.0 pid=<pid>
   [<ms>] I flag: /data/local/tmp/wtfg3/control-panel-on present
   [<ms>] I force-open: /data/local/tmp/wtfg3/control-panel-open present
   [<ms>] I target: G3 build 38460 supported
   [<ms>] I gate: /system/lib64/libew_gls.so build-id 54323da7...539e5 ok   (x3 imágenes)
   [<ms>] I bind: shared EW symbols verified
   [<ms>] I bind: mod EW symbols verified
   [<ms>] I bind: EwDoneViewport verified
   [<ms>] I slots: 3 installed (key, bsp, viewport), RELRO restored
   [<ms>] I ready: G3 EW bindings verified
   [<ms>] I gui: first EwBspKeyEventProcess pass root=CoreRoot
   [<ms>] I panel force-open: flag /data/local/tmp/wtfg3/control-panel-open
   [<ms>] I panel attached: right edge with background, border and title
   [<ms>] I panel detached            (al pulsar Back)
   ```
   Si aparece `panel content build failed, detached` o `disabled: ...`, el gate o un símbolo
   falló (no se dibujó nada); la línea anterior dice el paso exacto. Leer también
   `control-panel.trace` y los tombstones que vuelca `-Phase verify`.
6. **Revertir** cuando acabes: `...\Test-LoaderOnHardware.ps1 -Phase revert`.

🟡 Pendiente: validación en gafas (gesto/flag, foco, convivencia con la UI stock). El código, los
tests host y el build cross están verificados.

## Commits

| Hash | Asunto |
| --- | --- |
| `e121541` | `docs(panel-visible): abrir bitacora con evidencia de simbolos/ABI EW` |
| `b228d78` | `feat(panel): expose stock-state getter and control-panel-open flag` |
| `0f62f82` | `feat(control-panel): draw visible EW content (background, border, title)` |
| _(este)_ | `docs(panel-visible): implementacion, resultados host/build y prueba en gafas` |

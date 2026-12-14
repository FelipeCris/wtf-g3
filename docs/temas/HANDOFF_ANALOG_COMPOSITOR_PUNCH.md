# Handoff — modo `plane-punch` del `analog-compositor` (G3 fw1600)

> **Estado vigente, Paso 9 (10 de diciembre).** El barrido del Paso 8 no encontró
> `CoreRoot` en gafas y ralentizó la GUI. La rama `fix/analog-compositor-punch-root`
> obtiene la raíz del contexto de `EwBspKeyEventProcess` o, si el panel ocupa ese
> slot, de `EwBspTouchEventProcess`. El nuevo binario pasó 632/0 en WSL con
> ASan/UBSan y MinGW, 185/0 en la regresión VOP y compiló con NDK r25c. Queda
> la [prueba en gafas del Paso 9](ANALOG_COMPOSITOR_G3.md#prueba-corta-en-gafas--paso-9)
> y la integración por el coordinador. El resto de este relevo archiva el Paso 8.

> Objetivo: `e3t_zv902`, fw `01.00.1600`, build `38460`. Tercer modo del mod
> `analog-compositor`, para comparar en gafas con `mode=gui` (ya en `main`).
> Rama: `docs/analog-compositor-punch-close` (sobre `fix/analog-compositor-punch`, desde `main` `5f0e9ae`).
> Este handoff documenta solo **estado** y **pendientes**.

## Idea del modo

El framework de terceros muestra el vídeo analógico en un plano **`VIDEO0`
propio en `order = 0`** (igual que nuestro `mode=plane`) y lo hace visible
**perforando `GRAPH0`**: pone a **alfa 0** el fondo de desconexión
`DuBackgroundBackgroundImage` desde el hilo GUI de Embedded Wizard, y lo
restaura al salir. Usa **NV12**, no ARGB. Evidencia:
`docs/temas/THIRDPARTY_DRAW_PATH_RE.md`.

`mode=plane-punch` reproduce eso de forma clean-room: mantiene nuestro plano
`VIDEO0` (motor existente) y, desde el hilo GUI (el hook de `push_frame` ya
instalado por `mode=gui`), aplica/retira el punzón sobre el `ViewsImage` del
fondo.

## Estado actual

- ✅ **Lógica del punzón** (`framework/mods/mods/analog-compositor/analog_compositor_punch.h`):
  localizar `CoreRoot` escaneando el segmento escribible de `libew_gls` por el
  singleton de la app (validado por su VMT), llegar al `ViewsImage`
  (`CoreRoot+0x1338`, `+0xa8`) y aplicar/restaurar (alfa 0 + color
  `0x00000000`, restaurando color y alfa guardados). Punteros de función
  inyectables para test. Offsets verificados en `libew_gls.so` 1600:
  `ViewsImage_OnSetColor` escribe `[img+0x78]`; `OnSetAlphaBlended` toca el
  bit 1 de `[img+0x40]`; fondo en `CoreRoot+0x1338`, `ViewsImage` en `+0xa8`.
- ✅ **NV12 en el motor** (`analog_compositor_engine.h`): `want_nv12` abre
  `VIDEO0` en NV12 y, sin escalador, escala ×3 el canvas a un scratch ARGB
  1920×1080 y deja que `dji_vop_push_argb` lo convierta a NV12 en el ring.
  Por defecto `want_nv12=false` → `mode=gui`/`mode=plane` quedan ARGB intactos.
- ✅ **Conf** (`analog_compositor_core.h`): `mode=plane-punch` y
  `fmt=auto|argb|nv12`. `ac_want_nv12()`: `auto` → NV12 solo en plane-punch;
  `plane` sigue ARGB.
- ✅ **Pegamento** (`analog_compositor.c`): gate de `libew_gls.so` (Build ID
  `54323da7...`), resolución de los dos setters y de las VMT de la app,
  bounds del segmento escribible, pipe de prueba de legibilidad tolerante a
  fallos; `CoreRoot` se localiza desde el hilo GUI (reintentos acotados,
  `AC_PUNCH_LOCATE_MAX=240`); el hook aplica el punzón; el worker pide
  abrir/cerrar el hueco según la vista; stats de `plane-punch`; restauración
  al retirar `analog-on` y espera acotada de restauración en `ac_exit` antes
  de quitar el hook.
- ✅ **Gate** (`analog_compositor_gate.h`): Build ID de `libew_gls.so`, VAs
  `ViewsImage_OnSetColor` `0x789fd4`, `OnSetAlphaBlended` `0x788ec8`, VMT
  `__vmt_ZV902Application` `0x6c90d10`, `__vmt_DuFPVApplication` `0x6c6e438`.
- ✅ **Fail-safe:** si el gate de `libew_gls`/símbolos/segmento falla, no se
  perfora nada, se registra (`punch: …`) y `plane-punch` se comporta como
  `mode=plane` (plano bajo la GUI, posiblemente invisible). El fondo **siempre**
  se restaura (al retirar `analog-on` y, best-effort, en la salida).
- ✅ **Build NDK r25c**, API 28, `-Wall -Wextra -Werror`: limpio.
  `llvm-readelf`: ELF64 AArch64 DYN, `NOW NODELETE`, único export
  `wtfg3_mod_entry`. Artefacto ignorado
  `framework/mods/build/mod_analog_compositor.so`, 53 032 B, SHA-256
  `e809b0dd3d3126ca20c382e5041cbdb69b32fa0de486a8439ee915ff4a823bf1`.
- ✅ **Pruebas host** (`test_analog_compositor.c`): **620/0** en WSL
  (ASan/UBSan) y MinGW. Casos de plane-punch: conf y `ac_want_nv12`; motor
  NV12 en `VIDEO0` sin escalador (push con `fmt=NV12`, luma escrita) y
  `mode=plane` ARGB intacto; `ac_punch_apply` (guardar, alfa 0 + color 0, orden
  de restauración inverso, idempotencia, counters, no-op sin `img`);
  `ac_punch_locate` (vmt correcto/incorrecto, bg nulo, fuera de bounds,
  segmento vacío).
- ✅ **Ruta N3 idéntica:** `dji_vop_display.{c,h}` **no** se tocó en esta rama
  (`git diff origin/main` vacío en `framework/sdr`). `test_dji_vop_display`
  sigue **185/0** (ASan/UBSan).
- ✅ **`mod.json` actualizado (`a1185a1`):** documenta `mode=gui|plane|plane-punch`,
  `fmt=auto|argb|nv12` y el gate de `libew_gls.so`, manteniendo `"default": false`.
- ✅ **Bitácora actualizada (`77feb97`):** añadido el **Paso 8** en
  `docs/temas/ANALOG_COMPOSITOR_G3.md` (causa, decisión, implementación,
  verificación re-ejecutada, prueba corta en gafas y tabla de commits).
- ✅ **Re-verificación completada:** `sh build.sh` con NDK r25c limpio (53 032 B,
  SHA-256 `e809b0dd3d3126ca20c382e5041cbdb69b32fa0de486a8439ee915ff4a823bf1`,
  único export `wtfg3_mod_entry` vía `llvm-readelf`); `test_host.sh` **620/0** en
  WSL (gcc 15.2.0, ASan/UBSan) y **620/0** en MinGW (MSYS2 UCRT64 gcc 16.2.0,
  `SANITIZERS=`); `test_dji_vop_display` **185/0** en WSL (ASan/UBSan);
  `git diff origin/main -- framework/sdr` y `git diff main -- framework/sdr` vacíos.
- 🟡 **Sin probar en gafas.** El efecto visible (plano `VIDEO0` por debajo de
  `GRAPH0` perforado), la localización de `CoreRoot` en vivo y la restauración
  del fondo stock al retirar `analog-on` quedan pendientes de prueba en HW.

## Archivos tocados en esta rama

- `framework/mods/mods/analog-compositor/analog_compositor_punch.h` (nuevo)
- `framework/mods/mods/analog-compositor/analog_compositor_core.h`
- `framework/mods/mods/analog-compositor/analog_compositor_engine.h`
- `framework/mods/mods/analog-compositor/analog_compositor_gate.h`
- `framework/mods/mods/analog-compositor/analog_compositor.c`
- `framework/mods/mods/analog-compositor/test_analog_compositor.c`
- `framework/mods/mods/analog-compositor/mod.json`
- `docs/temas/ANALOG_COMPOSITOR_G3.md`
- `docs/temas/HANDOFF_ANALOG_COMPOSITOR_PUNCH.md`

Commits en la rama (desde `main` `5f0e9ae`):

| Hash | Asunto |
| --- | --- |
| `4e5a3e2` | `feat(vop): engine NV12 path for VIDEO0 (plane-punch), ARGB unchanged` |
| `f6e8063` | `feat(analog-compositor): plane-punch mode holes GRAPH0 so VIDEO0 shows` |
| `b52c6e3` | `docs(handoff): modo plane-punch del compositor -- estado y pendientes` |
| `a1185a1` | `docs(analog-compositor): document mode=plane-punch and fmt in mod.json` |
| `77feb97` | `docs(analog-compositor): Paso 8 plane-punch, verification and goggles test` |
| *(este commit)* | `docs(handoff): close plane-punch docs and record re-verification` |

## Pendientes concretos para cerrar

1. ✅ **`mod.json`:** actualizado (`a1185a1`).
2. ✅ **Bitácora Paso 8** en `docs/temas/ANALOG_COMPOSITOR_G3.md`: añadida (`77feb97`).
3. ✅ **Re-verificación:** `build.sh` (NDK r25c, único export `wtfg3_mod_entry`),
   `test_host.sh` WSL (620/0 ASan/UBSan) y MinGW (620/0), `test_dji_vop_display`
   (185/0), `git diff origin/main -- framework/sdr` vacío.
4. 🟡 **Prueba en gafas (para el humano), lo más corta posible:**
   - compilar (`build.sh`); `Set-Alias adb …\platform-tools\adb.exe`;
   - `adb shell "printf 'mode=plane-punch\n' > /data/local/tmp/wtfg3/analog-compositor.conf"`
     (por defecto `fmt=auto` → NV12);
   - `-Phase preboot` con el `.so` nuevo (+ `analog-source` opcional) y
     **reinicio físico**; fases `enable-adb` y `permissive`;
   - `adb shell touch /data/local/tmp/wtfg3/analog-on` y **mirar la gafa**: el
     canvas debe verse a pantalla completa (`VIDEO0` bajo una GUI con el fondo
     perforado), con menús/OSD stock aún visibles encima;
   - `adb shell rm /data/local/tmp/wtfg3/analog-on`: el fondo de la GUI vuelve.
   - En `analog-compositor.log` esperar: `gate: build-id verified libew_gls.so`
     (o `punch: …` si falla), `punch: EW setters resolved; …`,
     `punch: open GRAPH0 hole (view=…)`, `stats: mode=plane-punch … punch_img=yes
     punches=N restores=M`. Si el plano sale negro con `fmt=nv12`, probar
     `fmt=argb`; si `punch_img=no`, la localización de `CoreRoot` no cuajó
     (subir `AC_PUNCH_LOCATE_MAX` o revisar el segmento escaneado).
5. 🟡 **Auditoría e integración por el coordinador:** revisar la rama
   `docs/analog-compositor-punch-close` y decidir merge/push a `main`. Sin push
   ni merge realizados desde este worktree.

## Reglas de delegación (obligatorias)

- Commits **incrementales por paso lógico**; `git add <solo tus archivos>`
  (nunca `-A`); `git commit -F <archivo-de-mensaje>`. Si hay `index.lock`,
  esperar y reintentar. El push lo hace el coordinador.
- **Alcance por dispositivo:** solo **G3**. La ruta **N3** de
  `dji_vop_display.{c,h}` queda **idéntica al upstream** y un test lo
  demuestra (`test_dji_vop_display` 185/0). No cambiar comportamiento N3.
- **Documentación agnóstica:** registrar solo estado y pendientes, nunca el
  motivo de una pausa. Marcar ✅/🟡/❌ con evidencia/rutas.
- **Gate por Build ID** de `libew_gls.so` (y `libduml_hal.so`/`libdisp_eng.so`
  que ya usa el mod). `default` del mod sigue en `false`. Sin secretos ni IDs
  de dispositivo en git; respetar `.gitignore` y el límite de 5 MiB.
- **Fail-safe:** ante cualquier duda, no perforar y restaurar siempre.

## PROMPT para el agente que continúe

```
Continúa el modo `plane-punch` del mod `analog-compositor` para DJI Goggles 3
(e3t_zv902, fw 01.00.1600, build 38460). Trabaja en un worktree aislado y
ramifica desde la rama `fix/analog-compositor-punch` (último commit f6e8063);
NO desde main. Lee primero docs/temas/HANDOFF_ANALOG_COMPOSITOR_PUNCH.md,
docs/temas/THIRDPARTY_DRAW_PATH_RE.md y docs/temas/ANALOG_COMPOSITOR_G3.md.

El código del modo ya está implementado y verificado en host (pruebas
620/0 con ASan/UBSan y MinGW; N3 test_dji_vop_display 185/0; build NDK r25c
limpio, único export wtfg3_mod_entry; dji_vop_display.{c,h} sin tocar). Tu
trabajo es cerrar la documentación y dejarlo listo para gafas, SIN cambiar la
lógica salvo que una re-verificación lo exija:

1. Actualiza framework/mods/mods/analog-compositor/mod.json para documentar
   mode=gui|plane|plane-punch y fmt=auto|argb|nv12. Commit propio (git add solo
   mod.json; git commit -F).
2. Añade el Paso 8 a docs/temas/ANALOG_COMPOSITOR_G3.md: causa (VIDEO0 en
   order=0 tapado por GRAPH0; solución = perforar el fondo EW
   DuBackgroundBackgroundImage a alfa 0 desde el hilo GUI, restaurándolo, como
   el framework de terceros, con NV12), decisión (modo nuevo; no tocar gui ni
   plane), verificación (host 620/0, N3 185/0, build + llvm-readelf) y una
   prueba corta en gafas para elegir conf (mode=plane-punch, fmt=auto/argb/nv12).
   Añade la tabla de commits. Commit propio (git add solo esa bitácora).
3. Re-verifica: sh build.sh con NDK r25c; sh test_host.sh en WSL
   (ASan/UBSan) y con SANITIZERS= (MinGW); test_dji_vop_display 185/0;
   git diff origin/main vacío en framework/sdr; único export wtfg3_mod_entry.
4. Informe final: rama, commits, qué quedó verificado y qué falta en gafas.

Reglas: commits incrementales por paso, git add SOLO de tus archivos (nunca -A),
git commit -F. Solo G3; ruta N3 idéntica y test que lo prueba. Documentación
agnóstica (solo estado y pendientes). Sin push ni merge a main; audita e integra
el coordinador. Sin hardware.
```

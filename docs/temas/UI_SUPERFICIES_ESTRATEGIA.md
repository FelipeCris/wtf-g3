# Estrategia de superficies de UI para inyectar lo nuestro (G3 fw1600)

> Decisión de Felipe + coordinador, 2026-12-09. Consolida los hallazgos de
> `SUBMENU_INJECTION_RE.md` y `THIRDPARTY_ANALOG_INSERTION_RE.md`.

## ❌ ARCHIVADO: parcheo del menú lateral principal (`DuThemedControlsMainMenu`)

El enfoque de `framework/mods/mods/menu-inject/` (parchear en caliente el vtable
`Reload`/`Dismiss`/`Postreload` del **menú principal siempre-vivo**) queda **archivado
como callejón sin salida**, confirmado en **3 pruebas en HW** (fw1600):

- **Intento 1** (parche temprano): el hook de Reload **sí disparaba** y corría toda la
  inserción, pero **crasheaba** `dji_glasses` (carrera con la init de la UI).
- **Intento 2** (parche tras esperar "EW GUI ready" + 1000 ms): **no dispara el hook**
  (el menú ya se construyó antes del parche → Reload no vuelve a correr salvo navegación),
  y **seguía congelando** la UI.

**Causa raíz:** el `Reload` del menú principal se invoca/recarga **durante el arranque**
(`DuFPVApplication_capsulePopUpMainMenu`, `dataSourceUpdated`), así que parchear su vtable
en vivo es un **lose-lose de timing**: temprano = crash, tarde = el hook no dispara. No es
viable en este hardware. El código se conserva en el repo solo como referencia; **no es el
camino.**

## ✅ Estrategia vigente: DOS superficies, ninguna toca el menú vivo

El framework de terceros usa dos superficies distintas; adoptamos el mismo reparto:

### 1. Entrada en la **lista de dispositivos** (Status → Switch) — para *fuentes* (analógico/SDR)
- Objeto: `DuStatusMenuUavSwitchMenu` + data-source `DuStatusMenuUavSwitchItemMenuDataSource`.
- **Estable porque es efímero/on-demand**: se crea de cero al abrir Status→Switch y se destruye
  al cerrar → **inmune a la carga tardía** (settle +5 s del loader, +15 s de boot). Sin carrera.
- **RE COMPLETA** (`SUBMENU_INJECTION_RE.md`, `THIRDPARTY_ANALOG_INSERTION_RE.md`). El framework
  de terceros inyecta **exactamente aquí** su entrada analógica → patrón probado.
- **Receta clean-room (código propio):** parche **RELRO** (`mprotect`+CAS, mismo primitivo que
  `menu_inject.c`) de los slots `Done`(10)/`Size`(11)/`At`(12) de
  `__vmt_DuStatusMenuUavSwitchItemMenuDataSource` + parches **GOT** de los setters de tipo/commit;
  **fail-closed por GNU Build ID** (`54323da7...`); respetar la barrera `lut[13]` (índice
  `>= stock_count`/`>= 13` → el firmware hace `EwPanic()`). Tarjetas con la fábrica nativa EW
  (`type 22/23`), `EwLockObject`/`EwUnlockObject` en el hilo GUI.
- **Estado: ✅ VALIDADO EN HW (2026-12-09).** Mod `framework/mods/mods/analog-source/`
  (`mod_analog_source.so`) probado en la 2ª G3 fw1600: `loader.log` con **un solo `start`,
  CERO crashes, boot marcado limpio**; la tarjeta **"WTF-G3 Analog"** aparece al final de
  Status→Switch (`At served WTF-G3 Analog index=10`); el **clic se detecta** y corre la ruta de
  selección (`opening WTF-G3 Analog confirmation` → `confirmed (diagnostic)`). Confirma que la vía
  lista-de-dispositivos NO sufre la carrera de boot del menú principal.
- **Clic cableado a acción real: ✅ VALIDADO EN HW (2026-12-09).** Al confirmar "WTF-G3 Analog" el
  mod publica `analog` en `/data/local/tmp/wtfg3/menu.cmd` (y `close` al cancelar o volver a una
  aeronave stock), vía escritura atómica (`link()`) en el hilo escritor para no bloquear el hilo
  GUI. En la 2ª G3 fw1600: `selection: WTF-G3 Analog confirmed` → `ipc: menu.cmd published
  command=analog`, con `menu.cmd` = `"analog\n"` (7 B). Sin daemon, las publicaciones siguientes
  fallan con `EEXIST` (buzón ocupado) de forma correcta: la escritura atómica no pisa un comando
  no consumido. Ver `docs/temas/ANALOG_CLICK_ACTION_SOL.md`.
- **Pendiente para ver vídeo analógico en pantalla:** el daemon `s2_sdr_daemon` corriendo (consume
  `menu.cmd` y enciende `analog-on`) + un **compositor** que lleve `sdr-canvas.bin` a la superficie
  de display (los viejos `display-hook`/`sdr-view`, aún no portados a este framework). Esa es la
  siguiente pieza.

### 2. **Panel de control deslizante** (izq→der) — para *toggles de mods, configuración, mods visuales*
- Es "nuestro menú WTF-G3" de control propiamente dicho.
- **RE EN CURSO** (`CONTROL_PANEL_RE.md`): determinar qué es (overlay EW / webview / superficie
  propia), desde dónde se lanza y cómo se anima; luego scaffold de un mod propio
  `framework/mods/mods/control-panel/`. Lo arranca Neon (documenta incremental); **Sol continúa**
  desde donde Neon se quede.

## Nomenclatura
Pendiente el rename global `wtfg3_* → wtfg3_` (ver memoria `wtfg3-rebrand`), que se ejecuta al final
sobre árbol estable. En estos docs/código se mantienen los nombres `wtfg3_*` mientras tanto.

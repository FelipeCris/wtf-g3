# Panel de control G3 — clic del 5D con el panel abierto

> **Fecha:** 2026-12-10 · **Objetivo:** `e3t_zv902` (DJI Goggles 3), fw `01.00.1600` build `38460`.
> **Rama:** `worktree-agent-ad5b466d74e1723fa` (worktree desde `main` `22d201c`) · **Tipo:** RE estática + implementación (sin hardware).
> **Certeza:** `✅ Confirmado` (ruta/símbolo/offset) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.

Bitácora propia de este frente. Contexto en `CONTROL_PANEL_NATIVE_MENU.md` §9.8: con el panel
`control-panel` v0.2.1 abierto no suena el pitido del 5D; al cerrarlo vuelve.

## 0. Objetivo

1. RE estática: dónde y cómo stock reproduce el clic del 5D (capa, función, parámetros, ajuste de
   usuario que lo silencia).
2. Reproducir ese clic desde `control-panel` cuando el panel consume una tecla, por la misma vía,
   respetando el ajuste del usuario, una vez por pulsación y sin bloquear el hilo GUI.
3. Fail-closed: si algo no se resuelve, el panel funciona igual, sin sonido, con
   `key sound: unavailable (...)` en el log.

## 1. Fuentes

| Evidencia | Ruta (solo lectura, fuera de git) |
| --- | --- |
| `libew_gls.so` stock 38460 (Build ID `54323da7526004b9e5c3d75d172539e5`) | `captures/full-dump-20261204-160932/system/lib64/libew_gls.so` |
| Framework de terceros (procedencia: conocimiento, no se copia código) | `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/lib/core/components/goggles-ui/libgoggles_ui.so` |

Herramientas: NDK r25c (`llvm-nm`, `llvm-objdump`, `llvm-readelf`) y Ghidra headless del repo.
Las salidas de desensamblado quedan fuera del repositorio (`%TEMP%`).

## 2. Bitácora

- ✅ Símbolos de audio en `libew_gls.so` (`llvm-nm -D`): capa genérica `MxAudio*`
  (`MxAudioG_Play @ 0x7cacbc`, `MxAudioSoundEffect_Play @ 0x7caf74`, `MxAudiog @ 0x6c29e80`) y capa DJI
  `DuAudio*` (`DuAudioDevice_Play @ 0x96615c`, `DuAudioG_HasButtonPressSoundEffect @ 0x966448`,
  `DuAudioFocusMoveSoundEffectDelegate_OnFocusMoved @ 0x966410`, `DuAudiog @ 0x6ca81c0`). También
  `MxFocusSoundEffectDelegate_OnFocusMoved @ 0x7364f4` y `DuThemedControlsMainMenu_playPresentSoundEffect @ 0x7ceba4`.
  Pendiente: cuál de ellas produce el clic del 5D.
- ✅ **El clic del 5D lo dispara la aplicación FPV en `DuFPVApplication_DriveKeyboardHitting @ 0x8586bc`**
  (`llvm-objdump`, 38460). Es el destino virtual de `CoreRoot__DriveKeyboardHitting @ 0x7261a4`
  (`ldr x4,[vmt,#416]`): `__vmt_DuFPVApplication+416 = 0x6c6e5d8` y `__vmt_ZV902Application+416 =
  0x6c90eb0` apuntan ambos a `0x8586bc` (relocaciones `R_AARCH64_ABS64`). Secuencia:
  1. `MxPowerManagementIdleManager_Tick` (siempre);
  2. si `aDown & 0xff != 0` (`ands w23,w21,#0xff` en `0x8586f8`): pulsación **o repetición**, nunca la liberación;
  3. si `!MxVirtualKeyboardG_IsVirtualKey(EwGetAutoObject(MxVirtualKeyboardg), key, char)` (`0x85871c`);
  4. si `DuAudioG_HasButtonPressSoundEffect(EwGetAutoObject(DuAudiog), key)` (`0x858740`);
  5. **`MxAudioSoundEffect_Play(raíz + 3552)`** (`add x0,x22,#3552` en `0x85874c`, `bl` en `0x858750`);
  6. después despacha la tecla (`CoreRoot_DriveKeyboardHitting`).
  El sonido va **antes** del despacho y no depende de quién procese la tecla: suena con cualquier
  tecla que llegue a la raíz.
- ✅ **Por qué el panel lo silencia.** `EwBspKeyEventProcess @ 0x968300` llama
  `CoreRoot__DriveKeyboardHitting(root, *key, 0, *edge)` con el código EW y el flanco que devuelve
  `EwBspGetKeyCommand`. Cuando nuestro hook consume la tecla, devuelve `-1` y la ruta stock no se
  ejecuta, así que el paso 5 nunca ocurre.
- ✅ **Puertas stock, funciones puras.**
  - `MxVirtualKeyboardG_IsVirtualKey @ 0x7958a8` devuelve verdadero si `char != 0` o si `key` es 55 o 151.
  - `DuAudioG_HasButtonPressSoundEffect @ 0x966448` devuelve falso solo si `key ≤ 42` y está en
    `{8, 9, 41, 42}` (máscara `0x60000000300`).
  - Ninguna de las dos lee `self` (`x0`). Para el 5D (EW 201, 205–209, `char = 0`) ambas dejan sonar.
- ✅ **El efecto `raíz+3552` (`0xde0`).** `DuFPVApplication__Init` hace `MxAudioSoundEffect__Init(raíz+3552, raíz, 0)`
  en `0x856254` (`XObject__Init` guarda el enlace en `+16`). La fuente va en `+40` (`raíz+3592`):
  `EwShareString(EwLoadString(0x6c6e158))`, una constante EW comprimida (pool `0x3ed69f0`, índice 9)
  que no se decodificó. En `+52` (`raíz+3604`) va la máscara de salida, a `2`, y en `+61`, a `0`.
- ✅ **`MxAudioSoundEffect_Play @ 0x7caf74`.**
  - Consulta `MxAudiog.Device->GetAudioOutputType` (`vmt+112`, que es
    `DuAudioDevice_GetAudioOutputType` → `DuGlassesGlasses__GetAudioOutputType`). Si la salida activa
    no está en la máscara `+52` del efecto, no suena.
  - Si la tarea anterior sigue sonando con los mismos parámetros, no la repite.
  - Si no, llama `Device->Play` (`vmt+88` = `DuAudioDevice_Play @ 0x96615c`).
  - `DuAudioDevice_Play` → `MxAudioDevice_Play` (crea un `MxAudioPlayTask`) → rellena el auto-objeto
    `DeviceAudioPlay` (`Source`, `Loop`, `Period`, `RoundStop`, `TaskID`) → `DeviceAudioPlay_Post`.
  - `DeviceAudioPlay_Push @ 0x6a4fac` serializa con protobuf (`pb_encode`) y lo encola
    (`DjiGuiMwOSALMutexTake/Give` + `SemaPost`). **No bloquea**: no espera respuesta.
- ✅ **Destino: `buzzer_play`.** `buzzer_play` se define en `system/lib64/libapp_util.so` y solo lo
  importa `system/bin/dji_glasses`, con un único `bl` en `0x2664c`. Ese manejador de mensaje GUI lee
  `{u32 taskId @0, char source[128] @4, u8 loop @132, u32 @136}` y llama
  `buzzer_play(taskId, source, loop, period)`. Su vecino llama `buzzer_stop`. 🟡 No se resolvió el
  identificador exacto del mensaje que enlaza `DeviceAudioPlay` con ese manejador; los campos coinciden.
  Los `.wav` de la interfaz están en `system/etc/audio/` (`2-ButtonAndSelectBox.wav`, `15-MoveFocus.wav`,
  `4-Back.wav`, …).
- 🟡 **Ajuste del usuario en stock.** En `libew_gls.so` no hay una cadena `DuStrings*` de "sonido de
  teclas", sí de volumen (`fpv_camera_shortcut_panel_volume_title`, `DeviceAudioVolume`, `DuAudioDevice.+344`).
  En stock, el clic lo controlan el volumen del sistema y la salida activa (máscara `+52`); ambos se
  aplican dentro de la misma ruta (`MxAudioSoundEffect_Play`/`DuAudioDevice`).
- ✅ **Ajuste del framework de terceros** (procedencia: `libgoggles_ui.so`, solo lectura, sin copiar código).
  - `mute_ui`, `mute_warnings` y `mute_all` (`etc/goggles-ui-audio.conf`) se guardan en
    `g_mute_ui_sounds @ 0x892c8`, `g_mute_warnings @ 0x892cc` y `g_mute_all_sounds @ 0x892d0`.
  - Se aplican en `hook_buzzer_play @ 0x382dc`, un gancho sobre `buzzer_play` en la GOT de
    `dji_glasses` (`pluginloader_hook_main_got`). Con `mute_all` descarta todo. Con `mute_ui`
    descarta las rutas que contienen `ButtonAndSelectBox`, `Selector`, `Back`, `SwitchSelectedBox`,
    `EnterMenu`, `ExitMenu`, `SwitchGear`, `MoveFocus`, `ParentMenu` o `SubMenu`. Con `mute_warnings`
    descarta `Warn`, `LowPower`, … .
  - Sus sonidos propios (`play_the third-party framework_sound @ 0x47d2c`, con `the third-party framework_navigation`) llaman al `buzzer_play` original.
  - **Consecuencia:** si nuestro clic sale por la misma ruta stock (`MxAudioSoundEffect_Play` del mismo
    efecto), llega al mismo `buzzer_play` con la misma fuente. Respeta el volumen stock y, si el
    framework de terceros está instalado, su `mute_ui`/`mute_all`, sin leer ningún ajuste nosotros.
- ✅ **Flanco.** `InputAgent::readKeyToQueue @ 0x16678` (`libewplatform_unity.so`) pasa el `value`
  de `EV_KEY` tal cual (1 pulsación, 0 liberación, 2 repetición del kernel). `EV_REL` sintetiza 1 y
  después 0. Stock suena con **todo `edge != 0`**, así que también con las repeticiones si el kernel
  las genera. 🟡 No sabemos si el 5D genera repeticiones (`panel-keydiag` las registraría como `event=repeat`).

### Decisión ✅

Cuando el panel consume una tecla con `edge != 0`, el mod hace lo mismo que stock en los pasos 3–5,
con los mismos objetos y funciones:

- `IsVirtualKey` y `HasButtonPressSoundEffect` sobre sus auto-objetos (`EwGetAutoObject`);
- `MxAudioSoundEffect_Play(raíz + 3552)`.

El resultado es el mismo clic, por la misma ruta, con los mismos ajustes, y una vez por evento de
bajada, igual que stock. No reproduce ningún `.wav` por su cuenta ni lee ajustes.

Huella (fail-closed):

1. Build ID ya verificado por `wtfg3_ew_panel_start`.
2. Símbolos con su segmento.
3. Código stock: en `DuFPVApplication_DriveKeyboardHitting+0x84..+0x98`, un `bl` a la PLT cuya
   entrada de GOT resuelve a `DuAudioG_HasButtonPressSoundEffect`, `tst w0,#0xff`, `b.eq`,
   `add x0,x22,#imm` y un `bl` cuya GOT resuelve a `MxAudioSoundEffect_Play`. El desplazamiento del
   efecto se toma de ese `#imm` (3552).
4. En cada uso, la raíz se comprueba por valor: `EwCastObject(raíz, DuFPVApplication) == raíz`,
   `[raíz+imm] == __vmt_MxAudioSoundEffect` y `[raíz+imm+16] == raíz`.

Si falla 1–3, el log dice `key sound: unavailable (...)` y el panel funciona sin sonido. Si falla 4,
ese uso no suena y queda registrado.

- 🟡 **Observación lateral, sin cambio.** Antes del sonido, `DriveKeyboardHitting` y
  `DuFPVApplication_DispatchEvent` llaman `MxPowerManagementIdleManager_Tick`. Con el panel abierto,
  las teclas consumidas no reinician ese contador de inactividad. No se ha observado ningún efecto. Si
  las gafas atenúan la pantalla o entran en reposo mientras se navega el panel, la causa probable es
  esta. Queda fuera del alcance de este cambio.

## 3. Implementación ✅ (host y NDK; 🟡 pendiente en gafas)

Archivos: `framework/mods/mods/control-panel/{key_sound.c, key_sound.h, control_panel.c,
test_control_panel.c, build.sh, test_host.sh, mod.json}` (v`0.2.2`) y un helper de solo lectura en
`framework/mods/ew_panel_ew.{c,h}`.

- **`wtfg3_ew_panel_mapped(lib, addr, size, code)`** (código compartido). Comprueba que el rango esté
  dentro de un `PT_LOAD` de la imagen ya verificada por Build ID, con `PF_R` (y `PF_X` si es código).
  Lo usa solo la huella. No cambian el escaneo de cajones, la señal de foco, los slots ni
  `mctutorial_guard.h`, y `panel-keydiag` no lo llama.
- **`key_sound.c`**
  - Decodificadores AArch64 puros: `wtfg3_a64_bl_target`, `wtfg3_a64_plt_got` (`adrp x16` / `ldr x17`
    / `add x16` / `br x17`) y `wtfg3_key_sound_scan` (busca el patrón de §2 en las 64 primeras
    instrucciones; cada `bl` debe pasar por un stub PLT cuya ranura de GOT contenga la dirección que
    devuelve `dlsym`).
  - `wtfg3_key_sound_bind()` se ejecuta en el hilo de init, solo si el panel ya enlazó. Resuelve 11
    símbolos (`EwCastObject`, `EwGetAutoObject`, `MxVirtualKeyboardG_IsVirtualKey`,
    `DuAudioG_HasButtonPressSoundEffect`, `MxAudioSoundEffect_Play`, `__vmt_DuFPVApplication`,
    `__vmt_MxAudioSoundEffect`, `MxVirtualKeyboardg`, `__vmt_MxVirtualKeyboardG`, `DuAudiog`,
    `__vmt_DuAudioG`) y `DuFPVApplication_DriveKeyboardHitting`, y aplica la huella. Nunca hace
    fallar el mod.
  - `wtfg3_key_sound_play(root, key, edge)` se ejecuta en el hilo GUI.
    - Con `edge == 0` no hace nada, igual que stock.
    - Si no, valida la raíz (cast y vmt/enlace del efecto) y aplica las puertas stock con sus
      auto-objetos. Después llama `MxAudioSoundEffect_Play(raíz+0xde0)`.
    - Escribe **una línea por intento**.
- **`control_panel.c`.** `wtfg3_key` llama `wtfg3_key_sound_play` solo si `wtfg3_panel_key` consumió la
  tecla. No cambia la lógica de apertura, cierre, navegación ni foco. Las teclas que van a stock
  suenan por la ruta stock, como antes.
- **Qué suena** (lo mismo que sonaría en stock si la tecla llegara a la raíz):
  - la pulsación que abre (207);
  - arriba/abajo, centro y Back;
  - la derecha que cierra;
  - las teclas tragadas durante el cierre;
  - las repeticiones del kernel (`edge = 2`), si las hay.

  Las liberaciones no suenan.
- **No bloquea.** `MxAudioSoundEffect_Play` → `DeviceAudioPlay_Post` solo encola un mensaje protobuf
  (§2). Es la misma llamada que stock hace en ese mismo hilo, dentro de `EwBspKeyEventProcess`.
- **Ajustes del usuario.** Al usar el mismo efecto y la misma ruta, valen el volumen y la salida de
  stock y, si está instalado, el `mute_ui`/`mute_all` del framework de terceros. El mod no lee
  ningún ajuste.

Líneas de log nuevas (`/data/local/tmp/wtfg3/control-panel.log`):

```text
I key sound: ready (stock MxAudioSoundEffect_Play root+0xde0 from DuFPVApplication_DriveKeyboardHitting+0x84)
I key sound: ew=207 edge=1 played (stock MxAudioSoundEffect_Play root+0xde0)
I key sound: ew=205 edge=1 skipped (stock gate: no button sound)        (no debería verse con el 5D)
I key sound: ew=205 edge=1 skipped (root layout mismatch)               (fallo de layout: ese uso, mudo)
I key sound: ew=205 edge=1 skipped (unavailable)                        (tras un "unavailable")
W key sound: unavailable (<símbolo> unresolved), panel stays silent
W key sound: unavailable (stock click sequence not found in DuFPVApplication_DriveKeyboardHitting), panel stays silent
```

## 4. Verificación host ✅

WSL, `cc` 15.2: `sh framework/mods/mods/control-panel/test_host.sh` → **23/23 PASS** (antes 22).
Con `SANITIZE=1` (ASan+UBSan) también **23/23 PASS**. Grupo nuevo: `PASS: key sound replays the stock
click for consumed keys, stock gates and layout respected, fail-closed when unresolved`.

- **Decodificadores sobre los bytes reales de 38460.** Los `bl` en `0x858740` y `0x858750` llevan a
  `0x611d68` y `0x5f79f8`. Los stubs llevan a los `JUMP_SLOT` `0x6cd6a10` y `0x6cc9858`. La huella
  devuelve `3552` en `+0x84`. Devuelve 0 si se intercambian los destinos, si otra función ocupa la
  GOT, si falta `tst`, si el stub no es `br x17`, si la GOT es ilegible, con `fn = 0` y fuera del
  mapa.
- **Raíces de prueba que no son `DuFPVApplication`.** Ningún clic en todo el recorrido anterior; cada
  intento queda registrado como `skipped (root is not DuFPVApplication)`.
- **Raíz FPV con efecto.**
  - Abrir (207), bajar, repetir (`edge = 2`), OK, la derecha que cierra y una tecla tragada durante
    el cierre dan 6 clics sobre `raíz+offset`, con 2 auto-objetos por clic.
  - Las liberaciones y las teclas que van a stock no dan clic.
  - Las puertas stock (`no button sound`, `virtual key`) y un layout incorrecto (otra vmt, otro
    enlace) silencian ese uso sin alterar la navegación.
- **Fail-closed.** Faltar cualquiera de los 11 símbolos, no estar mapeado, una GOT ajena, sin `tst` o
  un desplazamiento desalineado dan `wtfg3_bind()` verdadero y `unavailable`. El panel abre, navega y
  cierra igual, sin sonido. Un bind limpio restaura el clic.

## 5. Build NDK r25c ✅

`aarch64-linux-android28-clang`, `-Wall -Wextra -Werror` (`build.sh` de cada mod):

| Mod | Tamaño | Exports dinámicos | `NEEDED` | `GLIBC_*` |
| --- | --- | --- | --- | --- |
| `mod_control_panel.so` | 57 112 B (antes 52 584) | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` (sin cambios) | 0 |
| `mod_panel_keydiag.so` | 41 368 B | solo `wtfg3_mod_entry` | `libdl`, `liblog`, `libc` | 0 |

SHA-256 de `mod_control_panel.so` (build local, fuera de git):
`4719f2aa5dc48ff842e7dbd88bdbfedab0e1c655a7011f593b09a7333ad8a31e`. En el código compilado,
`wtfg3_key_sound_play` llama `IsVirtualKey` con `w2 = 0` y compara `[efecto]` y `[efecto+16]` antes
del `blr` a `MxAudioSoundEffect_Play`.

## 6. Prueba en gafas (para Felipe) — 🟡 no ejecutada aquí

Unidad: 2.ª G3 (`e3t_zv902`, fw `01.00.1600`, build `38460`). Desde `<REPO_ROOT>`, **después de
integrar esta rama en `main`**.

0. **Compilar** (Git Bash, en `<REPO_ROOT>`):
   ```sh
   NDK_CC=/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang.cmd \
     sh framework/mods/mods/control-panel/build.sh
   ```
   Hace falta también `framework\mods\build\libwtfg3_loader.so` (loader de `main` con el guard McTutorial).
1. **PowerShell como Administrador:**
   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass -Force
   $test = '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1'
   $adb  = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   ```
2. **Unidad limpia:** con las gafas conectadas por USB y encendidas, `& $test -Phase revert`.
   Después, reinicio **físico**: mantener pulsado el botón de encendido hasta que se apaguen y volver
   a encenderlas.
3. **Comprobar:** `& $test -Phase status`, `& $adb shell getprop ro.build.version.incremental` y
   `& $adb shell ls /data/local/tmp/wtfg3/`. Seguir solo si salen `e3t_zv902`, `38460` y `uid=0`, y
   no aparece ningún `*-open`.
4. **Desplegar:**
   ```powershell
   & $test -Phase preboot -Loader '<REPO_ROOT>\framework\mods\build\libwtfg3_loader.so' -Mods '<REPO_ROOT>\framework\mods\build\mod_control_panel.so' -Flags 'control-panel-on'
   ```
5. **Reinicio físico** y esperar a la vista FPV con todos los menús cerrados.
6. **Escenarios** (con el volumen del sistema audible):
   1. **Referencia stock.** Con el panel cerrado, pulsar 5D abajo y arriba (abren y cierran cajones).
      Se oye el clic normal de DJI. Memorizarlo.
   2. **Abrir.** 5D izquierda: el panel entra por la derecha y **se oye el mismo clic** (antes, mudo).
   3. **Navegar.** Abajo, abajo, arriba: **un clic por pulsación**, igual al de stock. Al soltar no
      suena nada. Mantener abajo pulsado 2 s: si stock repite el clic al mantener una tecla, aquí
      también; si no, suena uno solo.
   4. **OK** (centro): un clic. **Cerrar** con 5D derecha: un clic y el panel sale.
   5. **Back** (abrir de nuevo con izquierda y cerrar con Back): un clic en cada pulsación.
   6. **Sonido bajado.** Bajar al mínimo el volumen de las gafas (ajuste de volumen de DJI)
      y repetir 2–4. Ni stock ni el panel deben sonar. Volver a subirlo.
   7. **Solo si la unidad tiene instalado el framework de terceros:** con su ajuste de sonidos de la
      interfaz desactivado (`mute_ui`), ni el 5D stock ni el panel suenan. Con él activado, ambos
      suenan. En una unidad solo con nuestro loader, este paso no aplica.
7. **Recoger logs:**
   ```powershell
   & $test -Phase verify
   & $adb shell cat /data/local/tmp/wtfg3/control-panel.log
   ```
   Líneas esperadas:
   ```text
   I start: control-panel v0.2.2 pid=<pid>
   I key sound: ready (stock MxAudioSoundEffect_Play root+0xde0 from DuFPVApplication_DriveKeyboardHitting+0x84)
   I bind: mod EW symbols verified
   I stock focus: clean (DuOSDView (base))
   I panel attached: right-edge native menu, 3 entries (Level2Menu, IconTextMenuItem, RegularFocusRing)
   I key sound: ew=207 edge=1 played (stock MxAudioSoundEffect_Play root+0xde0)      (6.2)
   I key sound: ew=205 edge=1 played (stock MxAudioSoundEffect_Play root+0xde0)      (6.3, una por pulsación)
   I key sound: ew=205 edge=2 played (...)                                           (6.3, solo si el 5D repite)
   I panel select: entry=<i> label=<texto> (log only)                                (6.4)
   I key sound: ew=209 edge=1 played (...)                                           (6.4)
   I key sound: ew=208 edge=1 played (...)                                           (6.4, cierre)
   I panel detached
   I key sound: ew=201 edge=1 played (...)                                           (6.5)
   ```
   Cómo leerlas:
   - `key sound: unavailable (...)` indica que la huella o los símbolos no casan. El panel funciona
     sin sonido; hay que enviar el log.
   - `played` en el log pero sin sonido audible (con el volumen alto) indica que la ruta de salida lo
     descarta. Hay que anotarlo y enviar el log.
   - `edge=2` indica que el 5D genera repeticiones. El clic repetido es entonces el comportamiento de
     stock.
8. **Revertir** y reiniciar físicamente:
   ```powershell
   & $test -Phase revert
   & $adb shell ls /data/local/tmp/wtfg3/
   ```
   No debe quedar ningún `*-on` ni `*-open`.

Pendiente 🟡 tras la prueba: confirmar en gafas el clic audible e idéntico al de stock, si existen
repeticiones `edge=2` y el silencio con el volumen al mínimo. Build `32055` sin verificar: si la
huella no casa, el resultado es `unavailable` (panel mudo).

## Commits

| Hash | Asunto |
| --- | --- |
| `cb56f47` | `docs(panel-key-sound): abrir bitacora del clic del 5D con el panel abierto` |
| `e6164f2` | `docs(panel-key-sound): RE del clic stock del 5D (DriveKeyboardHitting -> MxAudioSoundEffect_Play)` |
| `56ebc2f` | `feat(control-panel): clic stock del 5D en las teclas que consume el panel (v0.2.2)` |
| `6f6c2f5` | `docs(panel-key-sound): implementacion, cifras host/NDK y prueba en gafas` |
| `9d6cdb2` | `docs(index): enlazar la bitacora del clic del 5D del panel` |
| _(este)_ | `docs(panel-key-sound): tabla de commits` |

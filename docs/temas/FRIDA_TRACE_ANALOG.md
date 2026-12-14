# FRIDA_TRACE_ANALOG — trazador frida de solo lectura del analógico del framework de terceros

> Bitácora de este frente. **Objetivo:** decidir si la salida CVBS del módem stock se activa por
> **configuración pura** (A: comandos `dji_mb_ctrl` o control USB) o por **su objeto sellado**
> subido al módem (B: `av_protected_upload_v1` a través del thunk `av_runtime_upload_v1`). También
> captura con fiabilidad los argumentos de procesos cortos (`fastboot`).
> Contexto: `THIRDPARTY_ANALOG_OBSERVE.md`, sección "dos grifos"; `SEALED_OBJECT_RE.md`, sección
> "CONFIRMADO EN GAFAS"; `RE_PLUGIN_ANALOG_VIDEO.md`, §3.

## Estado

- ✅ Herramienta preparada y probada **en el host** (sintaxis, carga en un proceso local inocuo,
  child gating con reanudación, parseo del lanzador). Revisada a mano: el `.js` no escribe.
- ✅ **Traza 1 en gafas (2026-12-10):** frida se adjunta por PID a `dji_glasses` sin colgar nada,
  pero **no captura el arranque del módem**: `dji_glasses` no lanza `brload`/`fastboot`/`dji_mb_ctrl`
  ni llama a `av_*`. Quien los lanza es `the third-party framework-analog-host --serve` (ver Registro).
- ❌→✅ **Traza 2 (2026-12-10):** adjunte al `--serve` correcto, pero el *child gating* congeló el
  `getprop` que lanza con `posix_spawn` y el analógico **no arrancó** (reinicio). Corregido: sin gating
  en `the third-party framework-analog*`; sus hijos se adjuntan sin congelar a partir del evento `spawn-ret`.
- ❌ **Traza 3 (2026-12-10, dos intentos):** frida rompe el arranque del analógico al adjuntarse al
  `--serve` mientras nace o a sus hijos (`host-ready -2`, `FM drain failed to start`). El módem volvió
  a stock limpio (`verify-stock code=0`).
- ✅ **Traza 4, modo mínimo (2026-12-10):** **secuencia completa** de arranque del módem capturada
  desde el `--serve` (ver Registro). Esa vez el analógico no llegó a dar video (`av_runtime_session_v2`
  devolvió `-115` a los 33,6 s; `start-video code=-125`, `held=1`, sin restaurar stock → reinicio).
  **Frida queda descartado en este frente**: impide el video. El resto se obtiene sin frida.
- ✅ **Resuelto sin frida (`Watch-AnalogSession.ps1`):** `dsp/l1c/cp/ap` de la sesión **no** son stock
  (ninguna de las 55 imágenes); `analog-before.bin` = `cp_nvram` de la unidad. ⇒ **B**. Detalle en
  `SEALED_OBJECT_RE.md` §CORRECCIÓN. 🟡 Pendiente: decodificar la cabecera completa (versión/fecha) en
  la próxima sesión.

## Archivos

| Archivo | Rol |
|---|---|
| `framework/sdr/frida_trace_analog.js` | Agente frida que solo lee (ganchos `Interceptor.attach`) |
| `framework/sdr/frida_trace_analog.py` | Host USB: adjunta, child gating, duración limitada, log y resumen A/B |
| `framework/sdr/Trace-ThirdPartyAnalog.ps1` | Lanzador por fases `setup` / `trace` / `stop` / `status` |
| `framework/sdr/build/logs/frida-analog-<ts>.log` + `.jsonl` | Salida (ignorada por git) |
| `<REPO_ROOT>\env\downloads\frida-17.27.5\` | frida-server descargado (ignorado por git) |

## Diseño

**Agente (`frida_trace_analog.js`)**: todo sale con `send()` hacia el host, que escribe en el PC.

- **exec y spawn**: `execve`/`execv`/`execvp`/`execvpe` (ruta y argv completo), `posix_spawn`/
  `posix_spawnp` (ruta y argv; al retorno, `rc` y PID del hijo), además de `system` y `popen` (cadena
  de comando). No se registra el `envp`.
- **Plugin analógico**: ganchos en los *thunks* exportados por `libanalog_video.so`:
  `av_runtime_session_v1`, `av_runtime_session_v2` y `av_runtime_upload_v1`. Cada uno hace `dlopen`
  del loader, luego `dlsym("av_protected_…")` y llama a `f(in, out)` con **los mismos argumentos**
  (`RE_PLUGIN_ANALOG_VIDEO.md` §3.2). Por llamada se registra:
  - los argumentos `a0..a5` como punteros o enteros, con su protección y el archivo mapeado si lo hay;
  - para cada par *(puntero legible, longitud plausible ≤ 64 MiB)*, la **longitud** y el **sha256 de
    los primeros `hashBytes` (64) bytes**. El contenido no se envía;
  - al retorno: `ret`, la duración y, en `session`, los 6 qwords de salida (descriptor).
  - Además: `dlsym` de nombres `av_*`, que muestra quién resuelve `av_protected_upload_v1`;
    `dlopen`/`android_dlopen_ext`/`dlclose` de rutas `analog` o `/blackbox/system/the third-party framework`; y un
    observador de módulos (`Process.attachModuleObserver`) que avisa si el loader **se descarga**.
- **`libanalog_loader.so`**: por defecto **no** se engancha dentro, porque el thunk hace
  `dlopen`/`dlclose` en cada llamada. Si el loader se descarga con ganchos puestos, revertirlos al
  salir podría tocar memoria ya desmapeada. Con `-HookLoader` se enganchan también
  `av_protected_session_v1/_v2` y `av_protected_upload_v1`. Solo conviene usarlo si una traza previa
  muestra que **no** aparece `module-removed` del loader.
- **open y openat** (`open`, `open64`, `__open_2`, `openat`, `openat64`, `__openat_2`): se registran la
  ruta, los flags y el fd cuando la ruta contiene `modem_firmware`, `/blackbox/system/the third-party framework`, `/tmp`,
  `/data/local/tmp`, `/dev/bus/usb` o `sparrow`. El tope es `openMax=3000` por proceso; al llegar, los
  ganchos se retiran.
- **ioctl de usbfs** (opcional): por defecto se activa solo en los **hijos**, no en `dji_glasses`. Cubre
  los fd abiertos de `/dev/bus/usb/…` y los ioctl de tipo `'U'`. Registra el número, el tamaño y la
  dirección. Con `-IoctlSetup` también decodifica la cabecera de CONTROL (bmRT, bReq, wValue, wIndex,
  wLength), BULK (ep, len), SUBMITURB (tipo, ep, len), SETINTERFACE y CLAIM. El tope es
  `ioctlMax=2000`; al llegar, el gancho se retira.

**Host (`frida_trace_analog.py`, `python -I`)**

- Usa `frida.get_usb_device()` y adjunta a `dji_glasses` por nombre, más los `the third-party framework-analog-host`
  existentes. Cada 2 s busca procesos `the third-party framework-analog*` nuevos.
- **Child gating**: a un hijo por `fork` se le adjunta solo el gating, para ver su `exec`. En un hijo
  por `exec`, el host registra `path` y `argv` desde el evento `child-added`. Esa es la vía fiable para
  `fastboot`, aunque el proceso dure milisegundos. Si el binario es `dji_mb_ctrl`, `brload`,
  `fastboot` o `the third-party framework-analog*`, se adjunta el script completo. Los intermediarios (`sh`, `toybox`…)
  reciben solo gating para seguir a sus hijos.
- **Cada hijo gateado se reanuda siempre** (`try/finally` en el worker). Al cerrar: se desactiva el
  gating, se reanuda lo que quede en la cola y en `enumerate_pending_children()`, se descargan los
  scripts y se desadjunta. Un segundo Ctrl+C no corta la limpieza.
- `persist_timeout=120`: si el enlace por ADB se corta, frida intenta reanudar la sesión.
- Al final imprime un **RESUMEN** con `fastboot`, `brload`, `dji_mb_ctrl` en orden, las llamadas
  `*upload*` y `*session*`, las incidencias y un **INDICIO A/B**.

## Garantías de solo lectura

- ✅ Revisión manual del `.js` (búsqueda de `Memory.`, `write`, `replace`, `patchCode`,
  `NativeFunction`, `NativeCallback`, `alloc`, `args[i] =`, `retval.`, `new File`, `CModule` y
  `Stalker`). La **única** API de instrumentación es `Interceptor.attach` (una sola llamada, en
  `hookAt`). `retval` se usa solo con `toInt32()`, `toString()` e `isNull()`. Las lecturas de memoria
  se limitan a cadenas, `argv`, `*pid`, los 6 qwords de `out` y como mucho 64 bytes por buffer (solo
  para el hash). Con `-IoctlSetup` se leen además ≤ 28 bytes de cabecera.
- `listener.detach()` solo retira **nuestros** ganchos, al llegar a un tope.
- No se llama ninguna función del proceso objetivo y no se escriben archivos desde él.
- Matiz: el **child gating** es un mecanismo propio de frida. Instrumenta `fork`/`exec` del objetivo
  para pausar a cada hijo hasta que el host lo reanuda. No cambia argumentos ni resultados, pero sí
  añade latencia a cada `fork`. Se puede desactivar con `-NoChildGating`.

## Riesgos

- 🟡 **Puede tumbar `dji_glasses` o `the third-party framework-analog-host`**: inyección de frida, latencia en hilos de
  tiempo real o hijos pausados mientras ADB está saturado. Todo es **volátil**: un reinicio físico de
  las gafas lo deja como estaba. No hay escritura en flash, OTP, el módem ni el sistema de archivos
  (salvo el binario de frida-server en `/data/local/tmp`, que `-Phase stop` borra).
- 🟡 **ADB saturado durante el analógico** (`THIRDPARTY_ANALOG_OBSERVE.md`): el enlace de frida va por
  ADB y puede congelarse. Con `persist_timeout` los mensajes deberían llegar al salir del analógico.
  Mientras tanto, un hijo gateado esperaría el *resume*. El *bringup* (`brload` y `fastboot`) ocurre
  **antes** de la saturación. Si el analógico no arranca o se cuelga con el gating activo, repite la
  traza con `-NoChildGating`.
- ⚠️ **Nunca** OTP ni reflash del Sparrow2 (`SEALED_OBJECT_RE.md`). Esta herramienta no los toca.

## sha256 del frida-server

Descarga oficial:
`https://github.com/frida/frida/releases/download/17.27.5/frida-server-17.27.5-android-arm64.xz`.
Se guardó en `<REPO_ROOT>\env\downloads\frida-17.27.5\`, una carpeta nueva bajo `env/downloads/`
(ignorada por git). Se descomprimió con `python -I` + `lzma` y no se ejecutó nada descargado en el PC.

| Archivo | Tamaño (B) | sha256 |
|---|---:|---|
| `frida-server-17.27.5-android-arm64.xz` | 24 705 440 | `c08b535a7c18ae094e0c2fee6d094982d48d4bd5e9125514e806734a4e6d4f10` |
| `frida-server-17.27.5-android-arm64` | 84 969 968 | `02cb10ff691adc60eff69450c99d9296b0a285f89374d6db8f8bd2b8a82f5967` |

✅ El sha256 del `.xz` coincide con el `digest` que GitHub publica para el asset
(`gh api repos/frida/frida/releases/tags/17.27.5`). La cabecera es ELF64 con `e_machine=0xb7`
(AArch64). `Trace-ThirdPartyAnalog.ps1 -Phase setup` vuelve a comprobar el sha256 del binario
descomprimido antes de empujarlo a las gafas.

## Pruebas en el host (2026-12-10, sin dispositivo)

- ✅ `node --check framework/sdr/frida_trace_analog.js`: sintaxis correcta.
- ✅ `python -I -m py_compile` (con el `.pyc` en `%TEMP%`): correcto.
- ✅ Parseo de `Trace-ThirdPartyAnalog.ps1` con el parser de PowerShell 5.1: 0 errores y solo ASCII.
  Ejecución en seco con un adb inexistente: se detiene con un mensaje claro.
- ✅ **Carga del `.js` con frida 17.27.5 en un proceso local inocuo** (`ping.exe`, `--device local`):
  `hello` y `ready` correctos. En Windows no existen los símbolos de libc, así que se informan como
  `sin simbolo …` sin fallar. `stats` funciona por RPC y el desadjunte es limpio
  (`reason=application-requested`).
- ✅ **Child gating de extremo a extremo** con un `python.exe` local que lanza `cmd /c rem` una vez por
  segundo. Llegan 10 eventos `child` con `path` y `argv` completos, el worker reanuda cada hijo y el
  proceso objetivo termina normalmente (código 0).
- ✅ APIs de frida 17 que usa el agente, presentes en el runtime: `Checksum.compute`,
  `NativePointer.toUInt32` y `shr`, `Process.attachModuleObserver`,
  `Module.findGlobalExportByName` y `Process.getCurrentThreadId`. El sha256 de 64 bytes calculado
  por el agente coincide con el que calcula `hashlib` en el host.
- ❌ (corregido) En frida-python 17, la señal `detached` entrega `(session, reason, crash)`. El host
  ahora toma los dos últimos argumentos (`*ev[-2:]`) y es robusto a la aridad en todas las señales.
- 🟡 No probado sin las gafas: ganchos reales de libc o bionic, `fork`/`exec` de Linux y frida-server
  en Android 9. Queda para la prueba en gafas.

## Prueba en gafas (Felipe)

Requisitos: las gafas encendidas y conectadas por USB al PC; el framework de terceros instalado y
en el menú normal (**no** en analógico); ADB root disponible. Todo lo que hace es volátil.

1. Abre **PowerShell** (no hace falta que sea de administrador) y permite scripts solo en esta
   ventana:
   ```powershell
   Set-ExecutionPolicy -Scope Process Bypass -Force
   ```
2. Define las rutas completas:
   ```powershell
   $ft   = '<REPO_ROOT>\framework\sdr\Trace-ThirdPartyAnalog.ps1'
   $test = '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1'
   $adb  = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   ```
3. Comprueba ADB y SELinux:
   ```powershell
   & $adb get-state             # debe decir: device
   & $adb shell getenforce      # debe decir: Permissive
   ```
   - Si `get-state` no dice `device`, habilita ADB root con `& $test -Phase enable-adb`.
   - Si dice `Enforcing`, ejecuta `& $test -Phase permissive`. Es temporal y vuelve a Enforcing al
     reiniciar.
4. **Setup** (empuja y arranca frida-server como root):
   ```powershell
   & $ft -Phase setup
   ```
   Lo esperado: `device=e3t_zv902 selinux=Permissive`, `frida-server local verificado (sha256 02cb10ff…)`,
   `frida-server corriendo como root (pid N)`, `frida-ps -U: … dji_glasses: 1` y `listo`.
5. **Verificación**:
   ```powershell
   & $ft -Phase status          # "frida-server corriendo" y "binario presente"
   ```
6. **Inicia la traza ANTES de entrar al analógico**:
   ```powershell
   & $ft -Phase trace -Seconds 180
   ```
   Espera a ver `objetivo dji_glasses -> pid N`, `the third-party framework-analog-host --serve -> pid M`, dos líneas
   `attached … (objetivo) script=True gating=True` (una por cada pid), luego `hello`, `ready` y
   `tracing … trazando 180 s`. Si dice `no hay the third-party framework-analog-host --serve vivo`, no pasa nada: si nace
   durante la traza lo verá el gating de `dji_glasses`.
7. **En las gafas**: entra al analógico desde el menú del framework de terceros. Espera a ver video
   unos **20 segundos** y luego **sal** al menú normal. Haz una cosa cada vez y espera a que la
   pantalla responda. Si ADB o la consola se quedan quietos mientras estás en analógico, es lo
   esperado; no desconectes el cable.
8. **Espera a que la traza termine sola** (180 s). Al final verás el bloque `RESUMEN` y la ruta del
   log. Solo si hace falta, Ctrl+C cierra limpio y reanuda los hijos.
9. **Para y limpia** el dispositivo:
   ```powershell
   & $ft -Phase stop            # "frida-server detenido y binario borrado del dispositivo."
   ```
10. **Revisa las líneas clave** del log, sustituyendo la ruta por la que imprimió el `RESUMEN`:
    ```powershell
    $log = '<REPO_ROOT>\framework\sdr\build\logs\frida-analog-AAAAMMDD-HHMMSS.log'
    Select-String -Path $log -Pattern '\[FASTBOOT\]|\[BRLOAD\]|\[MBCTRL\]|\[UPLOAD\]|\[SESSION\]|module-removed|CRASH|INDICIO'
    ```
11. **Cómo interpretarlo**:
    - `[FASTBOOT]`: el `argv` completo de `fastboot`, con la carpeta del perfil y las imágenes que
      flashea. Es el detalle que faltaba en `SEALED_OBJECT_RE.md`.
    - `[MBCTRL]`: la **secuencia** completa de `dji_mb_ctrl`, en orden y con argumentos (`-R diag -g …`).
    - `[UPLOAD] av-call … av_runtime_upload_v1`, o un `dlsym` de `av_protected_upload_v1`, ⇒
      **indicio B** (sube su objeto al módem). Anota `bufs[].len` y `sha256`.
    - Sin ninguna línea `[UPLOAD]` y con comandos `[MBCTRL]` ⇒ **indicio A** (configuración pura,
      replicable).
    - `[SESSION] av-ret … out6`: el descriptor de sesión (muestreo y bloque). Por sí solo no decide
      A frente a B.
    - Líneas `open` con `/tmp` o `/data/local/tmp` y flags de escritura (`0x41`, `0x241`, `0x42`…)
      indicarían que algo se descifra a un archivo.
    - Si aparece `module-removed` de `libanalog_loader.so`, el loader se descarga y `-HookLoader`
      **no** es seguro.
12. Si las gafas quedan raras o algo se cuelga: **reinicio físico**. Todo es volátil y SELinux vuelve
    a Enforcing. Pasa el `.log` y el `.jsonl` (están en `framework\sdr\build\logs\`, ignorados) al
    siguiente agente.

Variantes opcionales para una segunda pasada:

- `& $ft -Phase trace -Seconds 180 -IoctlSetup`: decodifica las transferencias de control y los
  `SETINTERFACE` de usbfs en los hijos (los ioctl van solo al `.log` y al `.jsonl`).
- `& $ft -Phase trace -Seconds 180 -NoChildGating`: úsala si con gating el analógico no arranca o se
  cuelga. Así se pierde el `argv` de los nietos, pero se conservan `posix_spawn`, `system` y `exec`
  dentro de `dji_glasses`.

## Plan B si frida no puede adjuntarse

| Síntoma | Causa probable | Qué hacer |
|---|---|---|
| `setup` se detiene con `SELinux no esta en Permissive` | Unidad recién reiniciada | `& $test -Phase permissive` y repetir `setup` |
| `frida-server no quedo corriendo` | Binario sin permisos o el demonio falló al arrancar | `& $adb shell /data/local/tmp/fs-17.27.5` en primer plano para ver el error; Ctrl+C y luego `-Phase stop` |
| `frida-ps -U no lista dji_glasses` o `unable to connect to remote frida-server` | frida no encuentra el servidor por ADB, o el nombre del proceso difiere | `& $adb kill-server; & $adb start-server`, repetir `setup`; si el nombre difiere, usar `-Target <pid>` (de `& $adb shell pidof dji_glasses`) |
| `attach-fail … unable to access process … (permission denied)` | SELinux Enforcing o ptrace bloqueado | Comprobar `getenforce`; `& $adb shell cat /proc/sys/kernel/yama/ptrace_scope` (si existe y vale 3, ptrace está prohibido) |
| `attach-fail … process is already being traced` o `TracerPid` ≠ 0 | Otro *tracer* o un anti-depuración del tercero | `& $adb shell grep TracerPid /proc/$(pidof dji_glasses)/status`; si no es 0, frida no puede adjuntarse: usar la vía sin ptrace (fila siguiente) |
| Cualquier fallo persistente | — | **Respaldo sin frida:** `framework\sdr\Watch-ModemCommands.ps1 -Phase start` antes de entrar al analógico y `-Phase collect` después (vigía de shell + ftrace `sched_process_exec`, sin ptrace) |
| `CRASH` o `detached reason=process-terminated` de `dji_glasses` | Latencia o inyección | Reinicio físico (volátil); repetir con `-NoChildGating -Ioctl off` |

## Registro

- 2026-12-10 — Bitácora abierta. En el PC: frida 17.27.5 (CLI y python) y node v26.
- 2026-12-10 — ✅ frida-server descargado y verificado (sha256 del `.xz` = digest oficial). Ver tabla.
- 2026-12-10 — ✅ `frida_trace_analog.js` escrito. Decisión: los ganchos de `av_*` van en los thunks
  de `libanalog_video.so` (estables) y no dentro de `libanalog_loader.so` (se carga y descarga en cada
  llamada); el loader queda opcional con `hookLoader`.
- 2026-12-10 — ✅ `frida_trace_analog.py` escrito y probado en local (Windows): adjunte, child gating
  con `argv` y resume, y desadjunte limpio. ❌→✅ aridad de `detached` en frida 17 corregida.
  Si el adjunte falla, el host sale enseguida (código 3).
- 2026-12-10 — ✅ `Trace-ThirdPartyAnalog.ps1` escrito; parseo correcto; `-Target` como passthrough.
- 2026-12-10 — 🟡 Pendiente: la prueba en gafas (Felipe).

- 2026-12-10 — ✅ **Traza 1 en gafas** (`framework/sdr/build/logs/frida-analog-*.log`, ignorado):
  adjunte a `dji_glasses` (pid 976) correcto; `RESUMEN: exec 2, open 408, av 0, dl 161`;
  **0** `fastboot`/`brload`/`dji_mb_ctrl`. Solo dos `sync&` (al **salir** del analógico) y un
  `dlopen libliveview_share.so` por segundo que devuelve `0x0` (no instalado). ⇒ `dji_glasses` no
  arranca el módem.
- 2026-12-10 — ✅ **Árbol de procesos** (de `observe-analog-20261210-101611.log`, `PPid`):
  `dji_glasses` (976) → `the third-party framework-analog-host --serve` (2998) → `--controller … 5658 36 memfd:196` (3164)
  → sesión `stdin` (3165); `--serve` → `--reader --interface 7 --endpoint 0x88 … --fm-monitor` (3166)
  y `--guard` (3168). `pluginloaderd` (2030) cuelga de init. 🟡 `brload`/`dji_mb_ctrl` cuelgan, por
  tanto, de `--serve` o de un descendiente. El `--serve` **ya existe** antes de entrar al analógico,
  así que el gating de `dji_glasses` no lo ve nacer y no recibe el script.
- 2026-12-10 — ✅ **Corrección:** `--target` del host acepta lista `pid[=nombre],…`; el lanzador
  añade el PID de `the third-party framework-analog-host --serve` (`pgrep -f`) como segundo objetivo (`-NoServe` lo
  desactiva). Los ganchos ioctl (`-Ioctl children`) ahora van a los procesos con nombre de script
  (`the third-party framework-analog*`, `brload`, …) y no a `dji_glasses`. Comprobado en el host: sintaxis Python y
  PowerShell, parseo `976,2998=the third-party framework-analog-host`.
- 2026-12-10 — ❌ **Traza 2 en gafas** (`frida-analog-20261210-202017.log`): adjuntes a `dji_glasses`
  (976) y a `the third-party framework-analog-host --serve` (4009, script y gating) correctos. Al entrar al analógico (+10,7 s)
  el `--serve` llamó a `av_runtime_session_v2` (buffer de 183 B, sha256 `cca3fa21…`, longitud 0x180,
  cadena en `the third-party framework-analog-host+0x33c7`), luego hizo `dlopen libanalog_loader.so`, `dlsym
  av_protected_session_v2` y `posix_spawn getprop ro.build.version.incremental` (hijo 16666, rc=0).
  **No llegó ningún `child-added`** para ese hijo: quedó congelado por el gating, el `--serve` esperó
  su salida y el analógico nunca arrancó. Al final, `device-lost` por el reinicio.
  - ✅ Hallazgo: en el `--serve`, la sesión pasa por el loader sellado (`av_protected_session_v2`) y lo
    primero que consulta es la versión del firmware (`ro.build.version.incremental`).
  - ✅ Contraste: en la traza 1 el gating sí funcionó con `fork` (los `sync&` de `dji_glasses`). ⇒ El
    gating de frida 17 en esta G3 **no es seguro con `posix_spawn`**.
- 2026-12-10 — ✅ **Corrección:** `gating_safe()` desactiva el gating en procesos `the third-party framework-analog*`
  (objetivo, exec gateado o poll). Cuando el gancho `posix_spawn` devuelve un hijo `the third-party framework-analog*` con
  rc=0, el host le adjunta el script **sin gating** en otro hilo. A `brload`/`fastboot`/`dji_mb_ctrl` no
  se adjunta: su `argv` ya queda en el evento `spawn`. Engancharse a mitad de una carga del módem sería
  un riesgo innecesario. Limitación 🟡: el adjunte tardío (~0,5–1 s) puede perder lo que haga el hijo
  en su primer segundo, y a los nietos lanzados por esos hijos se llega por la misma vía `spawn-ret`.
  Comprobado en el host: compilación y `gating_safe`/`rc_ok`.

- 2026-12-10 — ❌→✅ **En gafas:** `frida-ps -U` falla con `unable to load libart.so` (la G3 es Android **sin ART**, solo nativo). frida no puede **listar** procesos, pero sí **adjuntarse por PID**. El lanzador ahora resuelve el PID con `pidof` vía ADB y pasa `--poll 0` (sin enumeración); los hijos se siguen por child gating. También se corrigió `$fps[0]` (tomaba la primera letra de la ruta de `frida-ps`).
- 2026-12-10 — ❌ **Traza 3 en gafas, dos intentos** (`frida-analog-20261210-202531.log` y
  `frida-analog-20261210-202903.log`; diagnóstico en `build/logs/diag-analog-crash.txt`, todo ignorado).
  Tras el reinicio, el `--serve` **no** existe hasta la primera petición analógica: `dji_glasses` lo lanza
  con `posix_spawn` (`[HOST] posix_spawn … the third-party framework-analog-host --serve`). El gating de `dji_glasses` vio
  el `fork`; el host se adjuntó por `spawn-ret`, y el adjunte tardó ~13 s y falló con `script-fail: the
  connection is closed`. Después, las dos sesiones dieron `connection-terminated` y frida-server cayó.
  `analog-session.log`:
  - Intento A (boot `3de51a2f…`): 1.ª petición `source stage=host-ready code=-2` «start rejected before
    receiver transaction». En la 2.ª (serve pid 3591), `preflight`/`stop-agent`/`quiet-preflight`/
    `load-candidate` daban `0`, pero `check-candidate code=-5` «candidate bootstrap FM drain failed to
    start» → `prepare-stock-boot`/`restore-agent`/`verify-stock` dieron `0` → `finish primary=-5 …
    recovered=1`, `host-entry serve code=-5` «fixed worker exited with failure».
  - Intento B (boot `a3f7580d…`): `host-ready code=-2` (rechazado).
  - ✅ `tombstone_00` (20:29, intento B) es de **frida-server** (`pid 3144, name: fs-17.27.5`,
    `signal 6 (SIGABRT), SI_TKILL`): se abortó él mismo. No lo mató un anti-depuración del tercero. Ocurrió
    mientras el host se adjuntaba por `spawn-ret` a un proceso a mitad de `exec`. El tombstone no trae
    `Abort message` y la sección `backtrace:` está vacía (binario estático sin símbolos); no hay más
    detalle que sacar de ahí.
  - ✅ **Sin daño persistente al módem:** el tercero lo restauró a stock con `verify-stock code=0`.
    `.s2.lock` sigue en 0600 y `.state` tiene 8192 B.
- 2026-12-10 — ✅ **Hallazgo:** todas las etapas `component=loader` (`preflight` … `verify-stock`) se
  registran con el **pid del `--serve`** ⇒ el loader sellado corre **dentro del `--serve`**. Las etapas son
  `preflight → stop-agent → quiet-preflight → load-candidate → check-candidate (bootstrap FM drain) →
  start-video → run-video → retire-video → prepare-stock-boot → restore-agent → verify-stock → finish`.
- 2026-12-10 — ✅ **Modo mínimo**, ahora el valor por defecto (`-Target serve`): adjunta **solo** al `--serve` ya vivo y
  en reposo, con `--no-child-gating`, `--ioctl off` y sin adjuntar a los hijos (`--attach-spawned` pasa a
  ser opcional y está desactivado). Si no hay `--serve`, el lanzador se detiene y pide entrar una vez al
  analógico sin frida. Comprobado en el host: sintaxis y `attach_spawned=False` por defecto.
- 2026-12-10 — ✅ **Traza 4 en gafas, modo mínimo** (`frida-analog-20261210-203748.log`, ignorado).
  Adjunte solo al `--serve` (pid 2938) en reposo, sin gating. Secuencia **completa** de la sesión, en
  orden (t = s desde el inicio):
  1. 24,5 `av_runtime_session_v2` (buffer de 182 B, **mismo** sha256 `cca3fa21…` que en la traza 2) →
     `dlopen libanalog_loader.so` → `dlsym av_protected_session_v2`.
  2. `getprop ro.build.version.incremental`, luego `getprop dji.sdrs_agent_service` ×2 (preflight).
  3. `open /vendor/modem_firmware/sparrow2/za530_pro/{ap,dsp,l1c,cp}.img`, y tras cada uno
     `sha256sum /tmp/g3-analog-the third-party framework/session/<img>`. ⇒ **copia** las 4 imágenes del perfil `za530_pro`
     a la sesión y verifica la copia.
  4. `setprop dji.sdrs_agent_service 0` (detiene el agente stock) y `getprop` de comprobación.
  5. `the third-party framework-analog-host --guard-inspect`, luego `--reader --interface 7 --endpoint 0x88 --duration 2
     --read-bytes 4096` (sonda de 2 s del grifo FM).
  6. 27,8 **`dji_mb_ctrl -S test -R diag -g 28 -t 1 -q 115 -s 0x3e -c 1 -o 10000000 00`** (un único
     comando de diagnóstico al módem).
  7. 30,8 `sha256sum session/analog-before.bin`, `getprop dji.sdrs_agent_service`.
  8. 31,5 **`brload /vendor/modem_firmware/sparrow2/bootarea.img`** (stock).
  9. 34,4–35,1 **12 × `fastboot flash … -B 1 -T 10000`**, en el orden stock de `s2_fastboot.json`:
     `modem-pub_key`=`bootarea.img`, `scp`=`za530_pro/scp.img`, `info`=`/cali/sdr/nvram/share_info.bin`,
     `amt`=`/cali/sdr/nvram/amt.bin`, `pwr`=`za530_pro/pwr.bin`,
     **`cpnvram`=`session/analog-before.bin`**, `rfnvram`=`/cali/sdr/nvram/rf_nvram.bin`,
     `ipc`=`za530_pro/ipc.bin`, **`dsp`/`l1c`/`cp`/`ap`=`session/*.img`** (las copias).
  10. 35,7 `--reader --interface 7 --endpoint 0x88 --duration 4294967295 --read-bytes 65536
      --async-urbs 32` (lector continuo) y **`--controller-upload /tmp/g3-analog-the third-party framework/session`**.
  11. 41,1 `--controller /tmp/g3-analog-the third-party framework/session 5880 36 memfd:196`. En la sesión anterior era
      `5658 36`: 🟡 el 1.er número parece la frecuencia elegida en MHz.
  12. 58,1 `dlclose` del loader; `av_runtime_session_v2` → **`-115`** a los 33 638 ms,
      `out6=[191, …, 4294967297, 0, 0, 1]`. Sin video; la interfaz volvió al menú.
  - **Conclusiones:**
    - ✅ No hay `av_runtime_upload_v1` en el `--serve`.
    - ✅ El arranque del módem es el **flujo stock** (`brload` + 12 particiones en RAM, el mismo que
      usa el agente) con **dos sustituciones**: `cpnvram` ← `analog-before.bin`, generado en la sesión
      tras el `dji_mb_ctrl … diag`, y `dsp/l1c/cp/ap` ← copias en `/tmp`.
    - 🟡 Si las copias son idénticas al stock, el analógico se activa por **configuración** (cpnvram +
      diag), es decir la vía A, replicable. Si difieren, hay imágenes alteradas (B).
    - 🟡 `--controller-upload` (≈5,4 s, sin adjuntar) es el otro candidato a la subida del objeto
      sellado.
  - 🟡 Fallo de esta sesión: `-115` sin causa conocida. Puede ser el efecto de frida en el `--serve` o
    algo de `--controller-upload`. Falta el `analog-session.log` de esta sesión.
- 2026-12-10 — ✅ Cierre de la traza 4: el `RESUMEN` automático dice «INDICIO A: sin *upload*; 1 comando
  `dji_mb_ctrl`». 🟡 Es provisional: no cubre `--controller-upload` ni compara las copias `.img`.
  `-Phase stop` mató frida-server y borró el binario del dispositivo (verificado).
- 2026-12-10 — ❌ **`analog-session.log` de la traza 4** (boot `bf2b59df…`, `--serve` pid 2938):
  - La sesión **previa sin frida** (mono 81–86 s) terminó limpia: `finish code=0 … recovered=1`.
  - Con frida: `preflight`, `stop-agent`, `quiet-preflight`, `load-candidate` y `check-candidate` dan
    `0`, y luego **`start-video code=-125`** (≈5 s después de lanzar `--controller`). Siguen
    `retire-video code=-115` y **`finish primary=-125 recovery=-115 held=1 recovered=0`**, y
    `host controller-start code=115 stop=failure` → `source stage=held`.
  - ⚠ Esta vez **no** hubo `prepare-stock-boot`/`restore-agent`/`verify-stock`: el módem quedó con
    la carga analógica en RAM y el agente stock detenido (`held`). Hay que reiniciar las gafas; el
    arranque vuelve a cargar el stock. Todo lo cargado está en RAM, no en memoria persistente.
  - 🟡 **Hipótesis (sin verificar):** el `--serve` lanza `--guard-inspect` antes de cargar el módem.
    Si ese guardia ve frida inyectado en el `--serve` (TracerPid o mapas `frida-agent`), la sesión
    podría cancelarse en `start-video` (`-125` = `ECANCELED`). También puede deberse solo a latencia.
    En ambos casos: **frida en el `--serve` impide el video**. Este frente queda cerrado para frida;
    lo que falta se obtiene sin frida.
- 2026-12-10 — ✅ `framework/sdr/Watch-AnalogSession.ps1` (sin frida, prioridad normal). Al aparecer
  `analog-before.bin` hace `ls`, `sha256` y `cmp` de cada archivo de la sesión contra
  `za530_pro/` y `sparrow2/`, guarda la cabecera de 64 B de los `.img` y compara `analog-before.bin`
  con los `cp_nvram` de `/cali` y `/vendor`. Registra el `cmdline` y los fds (usb/memfd/sesión) de
  cada `the third-party framework-analog*`. Copia los archivos < 64 KiB a una carpeta ignorada; esos `.bin` **no se
  suben** (pueden llevar calibración de la unidad). Comprobado en el host: sintaxis de PowerShell y
  `sh -n` del script del dispositivo.

## Commits

| Hash | Asunto |
|---|---|
| `d27cc59` | docs(frida): abre bitacora FRIDA_TRACE_ANALOG (trazador solo lectura del analogico) |
| `07d2c0f` | docs(frida): frida-server 17.27.5 android-arm64 descargado y verificado (sha256 = digest oficial) |
| `1d200a0` | feat(sdr): frida_trace_analog.js -- trazador solo lectura (exec/spawn, open filtrado, av_runtime_*, dlsym/dlopen, ioctl usbfs opcional) |
| `ad62140` | feat(sdr): frida_trace_analog.py -- host USB con child gating (resume siempre), duracion limitada, log en build/logs |
| `5f562a6` | feat(sdr): Trace-ThirdPartyAnalog.ps1 -- fases setup/trace/stop/status del trazador frida |
| `d99e19d` | feat(sdr): Trace-ThirdPartyAnalog.ps1 -- passthrough -Target (nombre o pid) al host |
| `f59b865` | docs(frida): bitacora completa -- diseno, garantias, riesgos, pruebas en host, prueba en gafas y plan B |
| `19eb314` | fix(sdr): trazador frida sin ART -- adjuntar por PID (pidof) y sin enumerar procesos (--poll 0) |
| `7ab788f` | fix(sdr): trazador frida -- adjuntar tambien a the third-party framework-analog-host --serve (quien lanza brload/dji_mb_ctrl) |
| `d085409` | docs(frida): traza 1 en gafas -- dji_glasses no arranca el modem; arbol de procesos y correccion |
| `ec290a2` | docs(frida): tabla de commits al dia |
| `ac4b72a` | fix(sdr): trazador frida -- sin child gating en the third-party framework-analog* (posix_spawn quedaba congelado) |
| `7b40285` | docs(frida): traza 2 -- gating congelo posix_spawn; sesion via av_protected_session_v2; correccion |
| `d74b8bf` | fix(sdr): trazador frida en modo minimo por defecto -- solo --serve en reposo, sin gating ni hijos |
| `c5ffee4` | docs(frida): traza 3 -- frida rompe el arranque; loader corre en --serve; modo minimo |
| `49b5f07` | docs(frida): tombstone_00 es frida-server (SIGABRT propio), no anti-depuracion |
| `e35e2f4` | docs(frida): tombstone de frida-server sin abort message ni backtrace |
| `8f4a2e5` | feat(sdr): Watch-AnalogSession -- vigia sin frida de la sesion analogica |

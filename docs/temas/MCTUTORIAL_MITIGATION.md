# Mitigación del fallo de primer arranque en `McTutorial::Manager` (G3)

Bitácora incremental. Objetivo: G3 `e3t_zv902`, fw `01.00.1600` (build `38460`); también
`01.00.1400` (build `32055`). Solo análisis estático; sin hardware. Binarios de referencia
(solo lectura, carpeta ignorada): `captures/full-dump-20261204-160932/system/lib64/libapp_util.so`
(Build ID `5b81dfd351ae6198136843356b7ce36b`), `.../libduml_osal.so`
(Build ID `8eab984f83c0cb1ab2b76af35bfd2ef2`), `.../system/bin/dji_glasses`.
Herramientas: `llvm-objdump`/`llvm-nm`/`llvm-readelf` del NDK r25c.

Antecedentes: `HANDOFF_MCTUTORIAL_CRASH_RE.md`, `MCTUTORIAL_CRASH_RE.md`,
`PANEL_KEYDIAG_FIRSTBOOT_SOL.md`, `THIRDPARTY_ANALOG_OBSERVE.md` ("Logs propios").

## 1. Mecanismo en DJI (`libapp_util.so` build 38460)

Nota de direcciones: el primer `LOAD` de `libapp_util.so` tiene `vaddr 0xd000` y `offset 0`;
las cadenas se leen en `offset = vaddr - 0xd000`.

- ✅ **El miembro `+0x38` es `mStateMachine`.** `runStateMachine()` (`0x1b9d64`) carga
  `[this+0x38]` (`0x1b9d8c`); si es cero registra `McTutorialManager: mStateMachine is nullptr`
  (cadena en `0x2e4e7f`, rama `0x1b9e24`) y devuelve `-1001`; si no es cero llama al slot
  virtual `+0x10` (`0x1b9d94`–`0x1b9d9c`). El valor `0x74` del tombstone no es nulo y se usa
  como puntero: fallo en `0x1b9d94`.
- ✅ **Creación del singleton.** `Manager::getInstance()` (`0x1b8534`) hace doble comprobación
  sobre `mInstance` (`.bss 0x385f98`) con `mLock` (`0x385f70`) y asigna con `operator new(232)`
  (`_Znwm`, `0x1b8564`–`0x1b8568`). El mismo constructor en línea aparece en otros dos sitios:
  `stateMachineTimer()` (`0x1b8730`–`0x1b8734`) y `onDroneTypeChangedCb()`
  (`0x1b8ae0`–`0x1b8ae4`). El constructor fuera de línea `Manager::Manager()` (`0x1b8310`)
  inicializa lo mismo.
- ✅ **Qué inicializa el constructor (232 bytes = `0xe8`):** `[0x00,0x20)` (`stp q0,q0`),
  `[0x20,0x28)`, `[0x30,0x32)` (`strh`), `[0x40,0xa8)` (`memset 104`), `[0xb0,0xe8)`.
  **No inicializa** `[0x28,0x30)` (lo escribe después `duss_osal_timer_create` como handle),
  `[0x32,0x40)` —**incluye `mStateMachine` en `+0x38`**— ni `[0xa8,0xb0)` (lo escribe
  `startMessageLoop`, `0x1b8838`). Es un defecto stock: `+0x38` queda con lo que tenga el
  bloque del heap.
- ✅ **Quién escribe `+0x38`.** Solo `onDroneTypeChanged()` (`0x1b8b74`): bajo el mutex
  `+0x40` lee el valor previo y, si no es cero, **lo destruye vía slot virtual `+0x20`**
  (`0x1b8ba4`–`0x1b8bb4`) y escribe cero; luego crea un `DialogAndFlightSM`,
  `DialogOnlyWithPointerSM` o `DialogOnlySM` (24 bytes) y lo guarda (`0x1b8c0c`, `0x1b8cb0`,
  `0x1b8d48`). Con basura en `+0x38`, esa ruta también fallaría. `runStateMachine()` lee
  `+0x38` **sin** tomar el mutex. `~Manager()` (`0x1b835c`) también lo destruye.
- ✅ **Temporizador.** `Manager::init()` (`0x1b85d8`) llama a `duss_osal_timer_create`
  (`0x1b8644`) con nombre `McTutorialStateMachineTimer` (`0x2e46ba`), callback
  `stateMachineTimer`, argumento `this`, periodo `1000000` µs y sin límite de disparos; si
  va bien llama a `startMessageLoop()` y después registra el callback de tipo de dron en
  `ProductManager` (`0x1b86b0`–`0x1b86d4`). En `libduml_osal.so`, `duss_osal_timer_create`
  (`0x69a8`) crea el hilo enseguida; el hilo hace `prctl(PR_SET_NAME)` con el nombre
  (truncado a 15 caracteres = **`McTutorialState`**, el hilo del tombstone), espera con
  `clock_nanosleep` absoluto el periodo y llama al callback en `0x701c`–`0x7020` (el marco
  `#01` del tombstone). Primer disparo: ~1 s después de `init()`, luego cada 1 s.
- ✅ **Orden de arranque.** `CoreManager::init()` (`0x221acc`) llama a
  `McTutorial::Manager::getInstance()` + `init()` (`0x221c60`–`0x221c64`). Lo invoca
  `init_core()` (`0x105f9c`), importado por `dji_glasses`; en `main` (`0xf714`) el orden es
  `duss_sketch_initialize` (`0xf7d0`, que es donde `libduml_frwk.so` hace `dlopen` del
  `self_lib`, es decir, nuestro loader) → … → `init_cm` (`0xfcf4`) → `init_core` (`0xfcf8`).
  Por tanto **el constructor de nuestro loader corre antes de que exista el `Manager`**, pero
  los mods se cargan ~5 s después del constructor (asentamiento del loader), casi seguro
  **después** de `init_core`.
- ✅ **Nadie más toca el singleton.** El slot GOT de `mInstance` (`0x376e98`, `GLOB_DAT`) solo
  se usa en `getInstance`, `init`, `stateMachineTimer`, `registerDroneTypeListener` y
  `onDroneTypeChangedCb`; ninguna otra biblioteca de `system/` importa símbolos
  `McTutorial::*`; no hay ruta que libere `mInstance` ni lo ponga a cero. `mLock`
  (`0x385f70`) está en el slot `0x376ea0`. `mInstance` y `mLock` caen en el `.bss` del segmento
  RW (`vaddr 0x36fd30`, `memsz 0x17060`).
- ✅ **El constructor solo escribe ceros** (no hay vtable en `Manager`; los `std::mutex` y
  `std::future` de libc++/bionic valen cero en su estado inicial). Por tanto un bloque de 232
  bytes **totalmente a cero** es exactamente un `Manager` recién construido, con la diferencia
  de que `mStateMachine` (`+0x38`) queda en `nullptr`, que es el caso que `runStateMachine()`
  ya maneja (`mStateMachine is nullptr`, `-1001`).
- ✅ Solo hay un `libapp_util.so` local (build `38460`; la copia de
  `snapshots/baseline-20261124/` es idéntica, sha256 `afe182d6…`). No hay binario de
  `01.00.1400` (build `32055`): el gate no lo reconocerá y la mitigación no actuará allí.

### Por qué inyectar código en `dji_glasses` puede dejar basura en `+0x38`

- ✅ `operator new` (libc++) usa `malloc` de bionic (jemalloc en Android 9), que **no** pone a
  cero los bloques reutilizados. El contenido de `+0x38` depende de qué bloque de la clase de
  tamaño de 232 bytes recibe la asignación y de lo que dejó su dueño anterior.
- ✅ La basura no nula falla en el **primer** disparo del temporizador (~1 s tras `init()`),
  o antes si llega `onDroneTypeChanged()` (destruiría el puntero basura vía slot `+0x20`).
- 🟡 **Cronología del pid 980 (primer arranque con `panel-keydiag`):** mod cargado en
  `ctor+6378 ms` (exploración desde `+5129 ms`, ~1,25 s en frío); última traza GUI en
  `uptime 16413 ms` con `passes=248`; el recorrido se armó (≥32 pasadas y ≥1000 ms) antes de
  `drawer: scan=time-limit` en `16282 ms`, así que la GUI empezó hacia `~15,3 s` de uptime.
  `init_core` precede al arranque de la GUI en la misma función de inicio (`0xfb70`), luego el
  primer disparo cae como muy tarde ~1 s después del arranque de la GUI: el crash (`≥16,4 s`)
  es compatible con **fallo en el primer disparo** y con que `init_core` ocurriera **a la vez**
  que la carga en frío del mod (dlopen + `init()` en el hilo del loader: asignaciones y
  liberaciones concurrentes que cambian el bloque/residuo que recibe el `Manager`). Sin mods
  el loader no hace asignaciones en esa ventana (diseño "zero heap churn"). No hay marca de
  tiempo de `init_core` en las capturas: es hipótesis, no confirmación.
- ❌ Que el código del mod escriba en el `Manager`: no hay referencias a `McTutorial` en el
  mod y la traza estaba en `stage=idle`.

## 2. Mitigación del framework de terceros (conceptual, clean-room)

Procedencia: cadenas e importaciones de `libthe third-party framework-gui-boot.so` (framework de terceros, solo
lectura, `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/share/gui-boot/`).
No se copia código.

- ✅ Importa `dlopen`/`dlsym`/`dladdr`, `__system_property_get`, `open/read` y `memset`, y
  contiene los nombres `_ZN10McTutorial7Manager9mInstanceE`,
  `_ZN10McTutorial7Manager11getInstanceEv`, `_Znwm`, `/proc/self/maps`,
  `ro.build.version.incremental` y `manager_default_allocate`.
- 🟡 Lectura: en el arranque de la GUI (antes de que exista el `Manager`) arma una
  "asignación fresca": comprueba imagen stock (build), símbolos stock (`mInstance`,
  `getInstance`, `_Znwm`), el **llamador** del asignador (el sitio de `new(232)` dentro de
  `getInstance`), la **reubicación** del asignador (slot de `_Znwm`) y los **permisos** del
  mapeo; si todo casa, la asignación del singleton pasa por un asignador propio que devuelve
  memoria a cero (`manager_default_allocate` + `memset`). Si el `Manager` ya existe, no toca su
  estado vivo ("already exists; leaving its live state untouched"). Cualquier rechazo deja el
  stock intacto ("profile rejected: …").

## 3. Diseño propio (decisión)

- ✅ **Momento:** el constructor del loader `self_lib` corre dentro de `duss_sketch_initialize`
  (`main+0xbc`, `0xf7d0`), **antes** de `init_core` (`0xfcf8`). Los mods se cargan en
  `ctor+5000 ms` como mínimo y en frío se solapan con `init_core`: **un mod llega tarde o
  compite**. ❌ Descartado implementarlo como mod. La mitigación va en el loader, ruta
  `self_lib` (solo G3), de forma síncrona en el constructor, antes de crear el hilo de trabajo.
- ✅ **Técnica distinta a la de terceros, sin parchear código ni GOT:** como el constructor del
  `Manager` solo escribe ceros, se **pre-siembra el singleton**: bajo `mLock`, si
  `mInstance == NULL`, se le asigna un bloque `calloc(1, 232)`. `getInstance()` lo encuentra y
  `init()` sigue igual (temporizador, bucle de mensajes, callback de dron). `mStateMachine`
  queda en `nullptr` hasta que `onDroneTypeChanged()` lo fije. El bloque es compatible con
  `operator delete` (`free`), aunque nunca se libera.
- ✅ **Fail-safe (cualquier fallo = no hacer nada):** identidad `dji_glasses` y `DISABLED`
  (ya existentes), bandera de exclusión `mctutorial-guard-off`, localizar `libapp_util.so` en
  `/proc/self/maps` (mapeo con offset 0), **Build ID** del `PT_NOTE` en memoria igual a
  `5b81dfd3…`, huellas FNV-1a de `Manager::Manager()`, `getInstance()` y el prólogo de
  `runStateMachine()` en memoria, slots GOT `0x376e98`/`0x376ea0` reubicados a
  `mInstance`/`mLock`, y permisos de mapeo (código legible, `.bss` `rw`). Si el `Manager` ya
  existe, se deja intacto. N3 y la ruta `LD_PRELOAD` no cambian.

- ✅ **Cadena de carga confirmada:** en `libduml_frwk.so` (build 38460),
  `duss_sketch_initialize` (`0x1388b0`) llama a `duss_sketch_update_attrib` (`0x138a44`), que
  usa `Add self_lib %s result %d` (`0x139ed4`) y es una de las dos funciones que llaman a
  `dlopen`. `dji_glasses main` llama a `duss_sketch_initialize` en `0xf7d0` y, después, a la
  función de inicio `0xfb70` (que contiene `init_core` en `0xfcf8`).

## 4. Implementación

- ✅ `framework/mods/loader/mctutorial_guard.h` (header-only, MIT, sin E/S propia): perfil
  `e3t_zv902 38460` (Build ID, tres huellas FNV-1a, `mInstance 0x385f98`, `mLock 0x385f70`, GOT
  `0x376e98`/`0x376ea0`, tamaño 232), lectura de `/proc/self/maps` en streaming con búfer fijo,
  cabecera ELF y nota GNU desde memoria **solo dentro del mapeo legible con offset 0**, consulta
  de permisos y siembra bajo `mLock`. Huellas medidas sobre el ELF local:
  `Manager()` `0x3c37ade01dcdcda2`, `getInstance()` `0xb61ab7b1f63cca64`,
  prólogo `runStateMachine()` `0x0d41407b3cca5fc5`.
- ✅ `framework/mods/loader/loader.c`: `mct_guard_run()` en el constructor, solo en la rama
  `self_lib`, tras la guarda de identidad, `DISABLED` y la reentrada, antes de crear el hilo de
  trabajo. Operaciones reales: `open/read/close` de `/proc/self/maps`,
  `pthread_mutex_lock/unlock` sobre el `mLock` stock y `calloc(1, 232)`. El hilo registra
  `mctutorial-guard: <estado> (profile=<perfil>)` tras `=== wtfg3-mods loader start …`.
  Bandera de exclusión: `/data/local/tmp/wtfg3/mctutorial-guard-off`. La ruta `LD_PRELOAD`
  (compartida N3+G3) no cambia.
- ✅ Estados posibles en el log: `fresh-allocation armed`, `manager already exists; live state
  untouched`, `opted out by flag`, y `skipped: …` (`maps unavailable`, `libapp_util.so not
  mapped`, `unexpected ELF layout`, `no build-id`, `unknown libapp_util build`, `mapping
  permissions`, `stock code fingerprint mismatch`, `GOT slots mismatch`, `lock failed`,
  `allocation failed`). Todo `skipped` deja el proceso como stock.
- 🟡 **Límites:** protege contra la basura del bloque inicial (la causa observada). No protege
  contra una escritura ajena posterior sobre el `Manager` (no hay evidencia de ella). Solo
  build `38460`; en `32055` registrará `unknown libapp_util build` hasta añadir su perfil.

## 5. Verificación host y build

- ✅ `framework/mods/loader/test_mctutorial_guard.c` (WSL, GCC 15.2): **62 comprobaciones**
  sintéticas sin fallos (parser de maps, lecturas troceadas de 1 y 4 bytes, línea larga,
  sufijos falsos y `(deleted)`, Build ID/ELF/huellas/GOT/permisos alterados, bloqueo y
  asignación fallidos, "ya existe" sin tocar `+0x38`, carrera con otro hilo que crea el
  `Manager` mientras tiene `mLock`). Con `WTF-G3_MCT_REAL_LIB` apuntando al `libapp_util.so`
  38460 local, **70 comprobaciones** sin fallos: la imagen stock mapeada en búfer da
  `fresh-allocation armed`, bloque de 232 bytes a cero, `mov w0,#232` en `0x1b8564` y
  `ldr x0,[x19,#56]` en `0x1b9d8c`; un bit alterado en `getInstance` da `code fingerprint
  mismatch` y un GOT sin reubicar da `GOT slots mismatch`.
- ✅ Mismo test con `-fsanitize=address,undefined`: 70/70, sin informes.
- ✅ `gcov`: **99,54 %** de las 218 líneas de `mctutorial_guard.h` ejecutadas.
- ✅ `framework/mods/loader/test_mct_smoke.sh`: compila el `loader.c` real como `.so` en host
  y lo carga con un driver (`WTF-G3_ALLOW_ANY_EXE=1`): sin biblioteca → `skipped:
  libapp_util.so not mapped`; con una `.so` x86_64 llamada `libapp_util.so` → `skipped:
  unexpected ELF layout`; con la bandera → `opted out by flag`. 3/3.
- ✅ `sh framework/mods/loader/test_host.sh` (WSL) completo: `test_health OK`,
  `test_hookkit OK`, `test_loader OK (59 checks)`, guard 62/62 y smoke 3/3.
- ✅ NDK r25c (`clang --target=aarch64-linux-android28`, mismas banderas que el Makefile):
  `libwtfg3_loader.so` ELF64 AArch64, `FLAGS_1 NOW GLOBAL NODELETE`, `NEEDED libdl.so libc.so`;
  exportaciones **idénticas** a las de `HEAD` antes del cambio (`wtfg3_health_signal`,
  `wtfg3_frames_flowed`, `wtfg3_health_active`; el loader no es un mod y no exporta
  `wtfg3_mod_entry`). Importaciones nuevas: `calloc`, `pthread_mutex_lock/unlock`.
  `mod_panel_keydiag.so` recompilado sin cambios: único export `wtfg3_mod_entry`.
  sha256 de esta compilación: loader `b599c8ef…`, panel-keydiag `fbf735f0…`.

## 6. Prueba en gafas (pendiente; la ejecuta el humano)

Objetivo: 2–3 **primeros arranques** con `panel-keydiag` y el loader con la mitigación, en la
G3 de pruebas (`e3t_zv902`, build `38460`), partiendo de la unidad revertida a stock.
PowerShell **como Administrador**. `$R` es la carpeta del repo que contenga esta rama
integrada (normalmente `<REPO_ROOT>`; si se prueba antes de integrar, la carpeta del worktree).

1. Compilar el loader y el mod con el NDK r25c.

   ```powershell
   $R = '<REPO_ROOT>'
   $N = 'C:\Android\ndk\android-ndk-r25c\toolchains\llvm\prebuilt\windows-x86_64\bin'
   Set-Location "$R\framework\mods"
   New-Item -ItemType Directory -Force build | Out-Null
   & "$N\clang.exe" --target=aarch64-linux-android28 -O2 -Wall -Wextra -fPIC -fvisibility=hidden -I. -o build\libwtfg3_loader.so loader\loader.c -shared '-Wl,-z,global' '-Wl,-z,nodelete'
   if ($LASTEXITCODE) { throw 'Fallo el build del loader' }
   $env:CC = '/c/Android/ndk/android-ndk-r25c/toolchains/llvm/prebuilt/windows-x86_64/bin/aarch64-linux-android28-clang'
   sh mods/panel-keydiag/build.sh
   if ($LASTEXITCODE) { throw 'Fallo el build de panel-keydiag' }
   & "$N\llvm-nm.exe" -D --defined-only build\mod_panel_keydiag.so
   ```

   Debe listar solo `wtfg3_mod_entry`.

2. Conectar la G3 por USB y comprobar el estado (solo lectura; no cambia nada).

   ```powershell
   $H = "$R\framework\install\Test-LoaderOnHardware.ps1"
   $adb = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
   powershell -ExecutionPolicy Bypass -File $H -Phase status
   ```

3. **Ciclo de primer arranque (repetir 3 veces, A, B y C):**

   1. Dejar la unidad en stock: `powershell -ExecutionPolicy Bypass -File $H -Phase revert`
      (si ADB no responde, antes `-Phase enable-adb` y `-Phase permissive`).
   2. Instalar loader y mod en un solo paso (enciende ADB, pone SELinux permisivo de sesión,
      limpia el estado anterior, instala, copia el mod y su marcador):

      ```powershell
      powershell -ExecutionPolicy Bypass -File $H -Phase preboot -Loader "$R\framework\mods\build\libwtfg3_loader.so" -Mods "$R\framework\mods\build\mod_panel_keydiag.so" -Flags panel-keydiag-on
      ```

   3. **Apagar las gafas del todo y volver a encenderlas** con el botón (reinicio físico: el
      `adb reboot` no funciona en esta unidad). Este es el "primer arranque" que se mide.
   4. Cuando aparezca la interfaz, mover el 5D una vez y esperar **al menos 45 s** sin tocar
      nada más. Anotar si se ve pantalla negra o reinicio de la interfaz.
   5. Recoger los registros (re-enciende ADB y permisivo tras el reinicio):

      ```powershell
      powershell -ExecutionPolicy Bypass -File $H -Phase verify
      & $adb shell 'grep -n -E "mctutorial-guard|loader start|mod loaded|crash|boot marked" /data/local/tmp/wtfg3/loader.log'
      & $adb shell 'ls -lt /data/tombstones/ 2>/dev/null | head -5'
      & $adb shell 'for t in $(ls -t /data/tombstones/tombstone_* 2>/dev/null | head -3); do grep -l McTutorialState $t; done'
      ```

   6. Pegar la salida completa en la conversación antes de pasar al siguiente ciclo.

| Señal en `loader.log` (por arranque) | Lectura |
| --- | --- |
| `mctutorial-guard: fresh-allocation armed (profile=e3t_zv902 38460)` justo después de `=== wtfg3-mods loader start` | ✅ La mitigación actuó antes de `init_core`. |
| Un solo `loader start` por arranque, `mod loaded: panel-keydiag …`, `boot marked clean after 30s` y **ninguna** línea `crashes=` | ✅ Criterio de éxito del ciclo. |
| `mctutorial-guard: manager already exists; live state untouched` | 🟡 El loader llegó después de crear el `Manager`: la mitigación no actuó. Pegar el log. |
| `mctutorial-guard: skipped: …` | 🟡 El gate no casó (build distinto o memoria distinta); el proceso sigue stock. Pegar el log y `getprop ro.build.version.incremental`. |
| `crash-guard: unclean previous boot, crashes=1` o un tombstone nuevo con `McTutorialState` | ❌ La mitigación no basta. Guardar el tombstone con `& $adb pull /data/tombstones/tombstone_00 <REPO_ROOT>\captures\` (carpeta ignorada). |

4. Al terminar los tres ciclos, dejar la unidad en stock:
   `powershell -ExecutionPolicy Bypass -File $H -Phase revert`.

Contraste opcional (A/B): repetir un ciclo con la mitigación desactivada creando la bandera
tras el `preboot` y antes del reinicio físico:
`& $adb shell 'touch /data/local/tmp/wtfg3/mctutorial-guard-off'`. El log mostrará
`opted out by flag`. Con solo 2–3 muestras por rama, el resultado orienta pero no prueba.

## Commits

| Hash | Asunto |
| --- | --- |
| `0a16f1e` | `docs(mctutorial): bitacora de mitigacion -- +0x38 = mStateMachine no inicializado por el constructor` |
| `b7b6b7f` | `docs(mctutorial): cronologia, mitigacion de terceros (conceptual) y decision de diseno` |
| `303af7a` | `feat(loader): guard de singleton McTutorial a cero (logica pura, G3 38460)` |
| `f08a609` | `test(loader): suite host del guard McTutorial (sintetica + imagen stock opcional)` |
| `7ef1537` | `feat(loader): armar el guard McTutorial en el ctor self_lib (solo G3)` |

El commit de esta actualización se obtiene con `git log --oneline -- docs/temas/MCTUTORIAL_MITIGATION.md`.

## Resultado en gafas (10 dic, coordinador)

Framework de terceros desinstalado antes (para no mezclar su mitigacion). Ciclo revert -> preboot (loader nuevo + `panel-keydiag`) -> reinicio fisico -> 5D -> 45 s -> verify.

- ✅ **Ciclo A:** `loader start pid 980`, `mctutorial-guard: fresh-allocation armed (profile=e3t_zv902 38460)` a +524 ms, `mod loaded: panel-keydiag`, `boot marked clean after 30s`; **sin `crashes=`**, sin tombstone, sin pantalla negra (antes 2/2 primeros arranques con el panel caian). Traza `stage=idle passes=23308 keys=20`.
- ✅ Validado de paso el presupuesto de recorrido (`PANEL_SCAN_BUDGET_SOL.md`): `drawer: scan=found visited=1073 containers=1 closed=1`; `stock_closed_250=yes` con el drawer cerrado y `no` al abrirlo (`dist=0,0,0,129 closed=0`); exceso puntual `time-limit after 3373 us, retry in 100 ms (1/3 consecutive)` seguido de `scan=found` (back-off correcto).
- ✅ **Ciclo B:** `loader start pid 976`, `fresh-allocation armed` a +517 ms, `mod loaded: panel-keydiag`, `boot marked clean after 30s`; sin `crashes=`, sin tombstone, sin pantalla negra. Reintentos de recorrido `time-limit ... (1/3 consecutive)` (max 5013 us) siempre seguidos de `scan=found`; nunca 3 seguidos.
- ✅ **Ciclo C:** `loader start pid 979`, `fresh-allocation armed` a +534 ms, `mod loaded: panel-keydiag`, `boot marked clean after 30s`; sin `crashes=`, sin tombstone. Un `stock_closed_250=unknown` puntual mientras un recorrido estaba en reintento (`time-limit ... 1/3`), esperado.

**Conclusion: ✅ VALIDADO EN GAFAS.** Primeros arranques con `panel-keydiag`: antes 2/2 caidos; con el guard 3/3 limpios (ciclos A, B, C). La causa (constructor de `McTutorial::Manager` que no inicializa `+0x38`) y la mitigacion (singleton a cero antes de `init_core`) quedan confirmadas.

# Estabilidad del loader `self_lib` en `dji_glasses` (G3 `e3t_zv902`, fw 1400/1600)

> **Rama de trabajo:** `experiment/loader-stability-gemini`
> **Objetivo:** Diagnosticar y corregir el ciclo de 5 reinicios de `dji_glasses` observado al cargar `framework/mods/loader/loader.c` vía `ro.boot.json`/`self_lib` con 0 mods instalados (`docs/temas/SESION_HW_LOADER_20261209.md`, Paso 5), manteniendo intactos el crash-guard, el kill-switch (`DISABLED`) y la equivalencia upstream del camino `LD_PRELOAD` (N3+G3).
> **Alcance hardware:** Análisis estático y compilación/tests únicamente en PC (NDK r25c `aarch64-linux-android28` + `gcc` host). Ninguna acción ejecutada contra hardware físico.

---

## 1. Resumen del fallo observado en hardware (Paso 5)

Fuente: `docs/temas/SESION_HW_LOADER_20261209.md:64-97`.

- **Dispositivo:** DJI Goggles 3 limpia (`e3t_zv902`, firmware `01.00.1600`, build `38460`), 0 mods instalados, SELinux en modo **Enforcing** tras reinicio físico.
- **Instalación verificada:** `/vendor/default.prop` con `ro.boot.json=/vendor/etc/wtfg3.json`, `/vendor/etc/wtfg3.json` (superset de `/system/etc/dji.json` añadiendo `process.dji_glasses.self_lib`), `/vendor/lib64/libwtfg3_loader.so` (SHA-256 `a22dfcaa1a03175558df83db99a6a7820874b404944dbae3a8db83bda6c9b766`).
- **Síntoma visual:** logo DJI → negro → la UI aparece ~2 s sin responder → negro → UI final funcional (ya en stock tras dispararse el crash-guard).
- **Evidencia en `/data/local/tmp/wtfg3/`:**
  - Archivos creados: `loader.log` (1602 B), `DISABLED`, `frames`, `state`, `main.lock`, `backup/`.
  - `loader.log` registró el arranque inicial (`pid 977`, `mode=self_lib`, `promoted RTLD_GLOBAL`, `mods dir /vendor (fallback)`, `mods loaded: 0`), seguido de `crash-guard: unclean previous boot crashes=1..5`, `LIMIT reached -> DISABLED written, running stock`.
  - Tras escribirse `DISABLED`, `dji_glasses` quedó estable en stock con `/vendor/etc/wtfg3.json` y `/vendor/lib64/libwtfg3_loader.so` todavía presentes.

---

## 2. Diagnóstico forense (RE de firmware stock vs. código propio)

### 2.1 Hechos confirmados — Firmware stock (ingeniería inversa)

- ✅ **Confirmado — Mecanismo de carga `self_lib` en `libduml_frwk.so` (firmware stock `system/lib64/libduml_frwk.so`):**
  - `dji_glasses` `main()` (`system/bin/dji_glasses` @ `0xf7d0`) llama a `duss_sketch_initialize()` → `duss_sketch_update_attrib()` (`libduml_frwk.so` @ `0x139450`).
  - Al recorrer las 82 entradas de `hal.device_list` de `dji.json`, 8 entradas (`/dev/wl_venc0..3` y `/dev/wl_vdec0..3`) no existen en `libduml_hal.so`; el bucle `0x13a1c0..0x13a358` recurre a `process.dji_glasses.self_lib` llamando `dlopen(path, 0x2)` (`RTLD_NOW | RTLD_LOCAL` en `0x13a238`) y guarda cada handle en `hal_lib_array[1..8]` vía `0x13a740` (máximo 9 slots).
  - `duss_sketch_close_hal_lib()` (`0x13a624`) solo es invocada por `duss_sketch_deinitialize()` (`0x138fa8`), que `dji_glasses` únicamente llama en la rama de error de `main()` (`0xfac8`).
  - Inmediatamente tras `duss_sketch_initialize()`, `dji_glasses` ejecuta `user_settings_wrapper_init*` (`0xfc1c`/`0xfc88`), `init_cm` (`0xfcf4`), `init_core` (`0xfcf8`), `gs_gui_init()` (`0xfe28` → `0xefec`, que hace `dlopen("/system/lib64/libew_gls.so", RTLD_LAZY)` + 4 `dlsym`), `emb_cmd_init` (`0xfefc`), `flight_record_init_wrapper` (`0xff54`), `gs_run()` (`0x10058` → `0xf3c4` → `ew_gui_start()`), y entra al bucle `sleep(100)` (`0x100b4`).
- ✅ **Confirmado — Comportamiento de `RTLD_GLOBAL` y `DF_1_GLOBAL`/`DF_1_NODELETE` en `linker64` del dispositivo (firmware stock `system/bin/linker64`):**
  - `android_namespace_t::get_global_group()` (`0x2add0`, concretamente `0x2ae4c..0x2ae50`) incluye una biblioteca en el grupo global **solo si `soinfo::get_dt_flags_1() & 0x2` (`DF_1_GLOBAL`)** está activo.
  - Los únicos llamadores de `soinfo::set_dt_flags_1()` (`0x2fa50`) en todo `linker64` son:
    1. `find_libraries()` (`0x15d94`/`0x15dac`), únicamente cuando el parámetro `add_to_global_group` (`x5`) no es `NULL` — `do_dlopen()` (`0x18a3c..0x18a70`) pasa `x5 = NULL` (solo `__linker_init` lo usa para `LD_PRELOAD`).
    2. `soinfo::prelink_image()` (`0x16ba4`), que lee `DT_FLAGS_1` directamente del encabezado ELF del `.so` en su carga inicial (y `find_libraries` en `0x15dfc..0x15e24` lo añade al grupo global si `!is_linked()` y `dt_flags_1 & 0x2`).
    3. `__linker_init` (`0x29d94` para `DF_1_NODELETE`, `0x2a3fc` para `somain`).
  - En `load_library()` (`0x1eb60..0x1ed94`), cuando un `.so` ya está cargado (hit por inodo), retorna inmediatamente (`0x1ed8c`) sin modificar `dt_flags_1`, y `find_libraries()` salta todo `soinfo` con `is_linked() == true` (`0x15c24`, `0x15d48`, `0x15dfc`).
  - `soinfo_unload_impl()` (`0x17c9c`) verifica `soinfo::can_unload()` (`0x17d5c` → `0x2fb80`), que respeta `DF_1_NODELETE` (`0x8`).
  - **Consecuencia clave:** En bionic API 28 de la G3, `dlopen(self_path, RTLD_NOW | RTLD_NOLOAD | RTLD_GLOBAL)` + `dlclose(h)` **NO promueve a `RTLD_GLOBAL`** un `.so` ya enlazado. En cambio, enlazar el `.so` con `-Wl,-z,global -Wl,-z,nodelete` fija `DF_1_GLOBAL | DF_1_NODELETE` en `DT_FLAGS_1`, que `linker64` honra de forma nativa durante el `dlopen` inicial de `libduml_frwk.so` sin necesidad de ningún `dlopen`/`dlclose` en tiempo de ejecución.
- ✅ **Confirmado — `libc.so` y bibliotecas de `dji_glasses` (firmware stock):**
  - `libc.so` `sleep()` (`0x47bc4`) usa `nanosleep()` (no `SIGALRM`).
  - Ninguna de las 26 `DT_NEEDED` de `dji_glasses` ni `libew_gls.so` sobreescribe símbolos estándar de `libc`/`libdl` (`malloc`, `free`, `fopen`, `pthread_create`, `dlopen`, `dlclose`, `getenv`, `setenv`, etc.) ni importa `setenv`/`putenv`.
  - Las tablas DJI de carga perezosa en `linker64` (`__dl_g_LzBuiltinExeS` @ `0x140118` y `__dl_g_LzBuiltinSoS` @ `0x140520`) están vacías (ceros) en G3 stock.
  - `dji_glasses.rc` (`system/etc/init/dji_glasses.rc`) define `service dji_glasses /system/bin/dji_glasses -g -f` como `user root` (sin `oneshot`), por lo que `init` reinicia el proceso cada vez que muere.

### 2.2 Hechos confirmados — Evidencia de Paso 5 y código propio (`framework/mods/loader/loader.c`)

- ✅ **Confirmado — Aislamiento A/B del fallo (`docs/temas/SESION_HW_LOADER_20261209.md:64-95`):**
  - Una vez escrito `/data/local/tmp/wtfg3/DISABLED`, `dji_glasses` funcionó de forma estable con exactamente el mismo `/vendor/default.prop`, `/vendor/etc/wtfg3.json` y `/vendor/lib64/libwtfg3_loader.so`.
  - El tamaño exacto de `loader.log` (**1602 B**) coincide con 6 arranques de `dji_glasses` y **cero** líneas extra: 1 arranque inicial (`224 B`) + 4 arranques sucios `crashes=1..4` (`4 × 284 B = 1136 B`) + 1 arranque límite `crashes=5` (`244 B`) = `1604 B` (variación de 2 B por PIDs de 3 vs. 4 dígitos).
  - Esto demuestra que: (1) solo `dji_glasses` escribió en `loader.log`, (2) `wtfg3_loader_dtor()` (`=== wtfg3-mods loader exit ===`) **nunca corrió** en ninguno de los 5 reinicios → `dji_glasses` murió de forma abrupta (señal fatal o `SIGKILL`, no `exit()` limpio), y (3) los 5 archivos en `/data/local/tmp/wtfg3/` se crearon y escribieron en Enforcing sin AVCs de `wtfg3`.
- ✅ **Confirmado — Defecto en `promote_self_global()` (`framework/mods/loader/loader.c:154-168`):**
  - Llama a `dladdr()` + `dlopen(self_path, RTLD_NOW | RTLD_NOLOAD | RTLD_GLOBAL)` + `dlclose(h)` desde el hilo de fondo a `t = 20 ms`, adquiriendo `g_dl_mutex` y `ProtectedDataGuard` en medio del arranque de `dji_glasses`, registrando falsamente `"promoted ... to RTLD_GLOBAL"` pese a que `linker64` ignora `RTLD_GLOBAL` en bibliotecas ya enlazadas.
- ✅ **Confirmado — Defecto de concurrencia en `g_log` (`framework/mods/loader/loader.c:92-103, 491, 578`):**
  - `g_log` (`FILE *`) se mantiene abierto toda la vida del proceso y `log_line()` escribe con `fprintf`/`vfprintf`/`fflush` sin `g_state_mu`, compitiendo con `wtfg3_loader_dtor()` (`fclose(g_log)`).
- ✅ **Confirmado — Referencia comparativa de `self_lib` funcional en G3 1600 (solo observación comportamental):**
  - Un `self_lib` funcional verificado en G3 `01.00.1600` (`e3t_zv902`) también llama a `pthread_create` + `pthread_detach` desde su constructor, pero: verifica `readlink("/proc/self/exe") == "/system/bin/dji_glasses"`, fija la librería sin `dlclose` ni `RTLD_GLOBAL`, usa syscalls directas (`open`/`write`/`close`) para log y marcadores en lugar de mantener `FILE *` abiertos o usar `stdio` periódico, no usa `opendir`/`qsort`/`getenv` en el init temprano, y difiere las acciones tardías tras la estabilización de la UI (`t ≈ 8.5 s` ctor → `t ≈ 10.3 s` UI temprana → `t ≈ 20 s` UI asentada).

### 2.3 Hipótesis descartadas (`❌ Descartado`)

- ❌ **Formato/tamaño/contexto SELinux de `/vendor/etc/wtfg3.json`:** descartado — el archivo funciona de forma estable tras escribirse `DISABLED` y su estructura (`process.dji_glasses.self_lib`) es equivalente al JSON operativo en G3 1600.
- ❌ **Denegaciones SELinux (AVCs) sobre `/data/local/tmp/wtfg3/`:** descartado — 0 AVCs de `wtfg3` en `dmesg` y los 5 archivos (`loader.log`, `DISABLED`, `frames`, `state`, `main.lock`) se escribieron en Enforcing.
- ❌ **Carga accidental de algún `.so` de `/vendor`:** descartado — `mods loaded: 0` en todos los arranques y `/vendor` stock no contiene `.so` en su raíz.
- ❌ **`memory_monitor` o conflicto de `setenv`/`putenv` o `SIGALRM` de `sleep()`:** descartados — `memory_mon.json` solo vigila `dji_csdk_server`, `dji_glasses` no importa `setenv`/`putenv`, y `libc.so` `sleep()` usa `nanosleep()`.
- ❌ **Incompatibilidad intrínseca de `pthread_create` + `pthread_detach` dentro del constructor `self_lib`:** descartado — confirmado en funcionamiento en la misma build `38460` (`01.00.1600`).

### 2.4 Hipótesis de causa raíz del reinicio x5 (`🟡 Hipótesis`)

> **Nota de rigor:** El Paso 5 no capturó `logcat`, `tombstone` ni traza de señal de `dji_glasses`. Por tanto, no es honesto afirmar qué línea aislada causó la muerte exacta en hardware. Sin embargo, el aislamiento A/B restringe al 100 % el origen al código que se ejecuta en `loader_self_lib_worker()` tras `early_disabled_present()` (y en particular tras `crash_guard_allows()`, líneas `framework/mods/loader/loader.c:477-516`), donde convergen **cinco riesgos concretos**:

1. 🟡 **Despertar prematuro a `20 ms` (`loader.c:482`):** `loader_self_lib_worker` se despierta en medio de la fase crítica de inicialización de `dji_glasses` (las 7 llamadas restantes de `dlopen` de `json_parse_hal`, `duss_hal_initialize`, `user_settings`, `gs_gui_init` con `dlopen("libew_gls.so")`, `ew_gui_start` y carga de drivers EGL/GLES), en lugar de esperar a que el arranque inicial de la UI concluya.
2. 🟡 **Llamada invasiva `dlopen(..., RTLD_NOLOAD | RTLD_GLOBAL)` + `dlclose(h)` en `promote_self_global()` (`loader.c:154-168, 505`):** adquiere `g_dl_mutex` / `ProtectedDataGuard` y ejecuta `soinfo_unload` sobre el propio loader a `t = 20 ms` compitiendo con los `dlopen` de arranque de `dji_glasses` (y además sin efecto real sobre `DF_1_GLOBAL` en `linker64`).
3. 🟡 **Hilo permanente `health_writer` golpeando `stdio` + `getenv` + `/data` cada 1 s incluso con 0 mods (`loader.c:252-268, 510-512`):** se lanzó en los arranques 1..5 y **no** en el arranque 6 (`DISABLED`). Cada segundo llama a `getenv("WTF-G3_STATE_DIR")`, `fopen(".../frames", "w")` (lock global de `stdio` en bionic + reserva/liberación de buffer `FILE` en el heap de `dji_glasses`), `fprintf` y `fclose`, coincidiendo temporalmente con la ventana de ~2 s donde la UI se congela y muere.
4. 🟡 **Uso intensivo de `stdio` (`FILE *g_log` abierto, `fopen`/`fprintf`/`fgets`/`sscanf`/`fclose`), `opendir`, `strdup`/`free` y `qsort(names, 0, ...)` en el camino `self_lib` (`loader.c:92-103, 188-238, 384-406, 485-514`):** en bionic API 28, la interacción de `stdio`/`dirent`/heap desde bibliotecas inyectadas dentro de `dji_glasses` es una superficie de riesgo conocida (`mod-framework-and-bionic.md` §2.1).
5. 🟡 **Ausencia de guarda de identidad de proceso (`/proc/self/exe`) y de telemetría monotónica:** el constructor `self_lib` no verificaba que el proceso anfitrión fuera `dji_glasses` antes de crear el hilo, y `loader.log` solo imprimía `time(NULL)` en segundos enteros, dificultando ubicar en qué milisegundo ocurre cada fase.

---

## 3. Plan de corrección propuesto (defensa en profundidad, código propio MIT)

Cambios acotados **exclusivamente al camino `self_lib` (G3)**, manteniendo el camino `LD_PRELOAD` (N3+G3) sin cambios funcionales:

1. **Guarda de proceso y reentrada en `wtfg3_loader_ctor()` (`self_lib`):**
   - Verificar `readlink("/proc/self/exe")` == basename `"dji_glasses"` (con override `WTF-G3_ALLOW_ANY_EXE=1` solo para pruebas en host) antes de crear ningún hilo.
   - Guarda atómica de inicio único (`__atomic_exchange_n`) + conservar `early_disabled_present()` por syscall `access()`.
2. **Eliminar `promote_self_global()` en tiempo de ejecución y usar `DT_FLAGS_1` nativo:**
   - Eliminar `dlopen(RTLD_NOLOAD | RTLD_GLOBAL)` + `dlclose(h)` en `self_lib`.
   - En `framework/mods/Makefile`, enlazar `libwtfg3_loader.so` con `-Wl,-z,global -Wl,-z,nodelete` (`DF_1_GLOBAL | DF_1_NODELETE`), verificado en `linker64` (`0x16ba4`, `0x15e04`, `0x2ae4c`, `0x17d5c`): expone `wtfg3_health_signal` a `dlsym(RTLD_DEFAULT)` desde la carga inicial y fija el `.so` contra descarga sin ningún `dlopen`/`dlclose` adicional.
3. **E/S 100 % por syscalls POSIX en `self_lib` (cero `stdio`, cero `FILE *`, cero heap `malloc`/`strdup`/`free`):**
   - `loader.log`: formateo en pila (`vsnprintf`) con timestamp `[<epoch> +<mono_ms>ms]` y escritura atómica `open(O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC)` + `write` + `close`.
   - `state`, `DISABLED`, `frames`, `mods_dir`, `/proc/self/comm`: lectura/escritura directa con `open`/`read`/`write`/`close` y parseadores puros sin `stdio` en `loader_config.h` (cubiertos por `test_loader.c`).
   - Descubrimiento de mods en `self_lib`: arreglo en pila `char names[MAX_MODS][128]` y ordenamiento por inserción en sitio (cero `strdup`, cero `free`, cero `qsort`).
   - Caché única de `state_dir` en pila al inicio del worker (cero llamadas repetidas a `getenv()`).
4. **Temporización en dos fases para no interferir con el init de `dji_glasses` sin perder el crash-guard:**
   - **Fase 1 (`500 ms`):** tras cerrarse `duss_sketch_initialize()` (pero mucho antes de la ventana de ~2 s), armar el crash-guard (`main.lock` + `state` `unclean=1` + chequeo `CRASH_LIMIT=5` → `DISABLED`) usando solo syscalls puras.
   - **Fase 2 (`+4500 ms`, total `5000 ms`, configurable vía `WTF-G3_SELF_LIB_DELAY_MS` en tests):** esperar a que `gs_gui_init` (`dlopen(libew_gls.so)`), `ew_gui_start()` y la UI inicial hayan arrancado por completo antes de limpiar `rt-*` y escanear/cargar mods.
5. **Cero hilos extra cuando hay 0 mods:**
   - Escribir `frames=0 health=0\n` una sola vez por syscall.
   - Si `mods loaded == 0` y `wtfg3_health_active == 0`, **no crear el hilo `health_writer`**.
   - Si `mods loaded > 0`, crear `self_lib_health_writer` usando solo syscalls puras (y reescribir solo cuando cambie el contador o el estado).
   - Al cumplirse `SURVIVE_S` (30 s), el watchdog marca `unclean=0, crashes=0` por syscall y el hilo worker **termina limpiamente** (0 hilos del loader activos en estado estacionario con 0 mods).

---

## 4. Implementación y verificación realizada (candidata lista para auditoría)

### 4.1 Qué se cambió y por qué evita el reinicio de `dji_glasses`

Todos los cambios son código propio (MIT) acotados al modo `self_lib` de G3 (`e3t_zv902`, fw `1400`/`1600`). El camino `LD_PRELOAD` (compartido N3+G3) conserva exactamente el comportamiento upstream `c140dbf`.

| Archivo | Cambio realizado | Por qué mitiga el reinicio en `dji_glasses` |
|---|---|---|
| `framework/mods/loader/loader_config.h` | Añadidos helpers puros portables sin `stdio`: `wtfg3_exe_matches_target()`, `wtfg3_parse_delay_ms()`, `wtfg3_parse_mods_dir_buf()`, `wtfg3_crash_state_parse_buf()`, `wtfg3_sort_name_table()` y constantes `WTF-G3_SELF_LIB_{TARGET_EXE,GUARD_DELAY_MS,MODS_DELAY_MS,MAX_DELAY_MS}`. | Permite implementar toda la lógica `self_lib` con syscalls POSIX puras y arreglos en pila (cero `FILE *`, cero `sscanf`, cero `strdup`/`free`/`qsort`), cubierta por pruebas unitarias en host. |
| `framework/mods/loader/loader.c` | 1. **Guarda de identidad en `wtfg3_loader_ctor()` (`self_lib`):** valida `readlink("/proc/self/exe")` == `dji_glasses` + guarda atómica `g_self_lib_started` antes de `pthread_create()`.<br>2. **Eliminado `promote_self_global()`:** se suprimió `dlopen(self, RTLD_NOW\|RTLD_NOLOAD\|RTLD_GLOBAL)` + `dlclose(h)` en tiempo de ejecución.<br>3. **Asentamiento en dos fases (`loader_self_lib_worker`):** Fase 1 (`500 ms`) arma el crash-guard tras desenrollarse `duss_sketch_initialize()`; Fase 2 (`+4500 ms`, total `5000 ms`, sobreescribible con `WTF-G3_SELF_LIB_DELAY_MS`) espera a que terminen `gs_gui_init` (`dlopen(libew_gls.so)`), `ew_gui_start()` y el render inicial de la UI antes de limpiar `rt-*` y escanear mods.<br>4. **E/S 100 % por syscalls POSIX en `self_lib`:** `self_lib_log()` escribe `[<epoch> +<mono_ms>ms]` con `open(O_APPEND\|O_CLOEXEC)` + `write()` + `close()` (sin `FILE *g_log` persistente ni lock global de `stdio`); `self_lib_crash_guard_allows()`, `self_lib_resolve_mods_dir()`, `self_lib_write_frames_once()` y `self_lib_run_watchdog()` operan con `open`/`read`/`write`/`close` y caché única de `state_dir`.<br>5. **Cero hilos extra con 0 mods:** escribe `frames=0 health=0` una sola vez y **no** crea `self_lib_health_writer` cuando `mods loaded == 0`. Tras `SURVIVE_S` (30 s) marca `unclean=0, crashes=0` y el hilo worker finaliza (0 hilos del loader activos en estado estacionario). | Elimina simultáneamente los cinco vectores de interferencia identificados durante el arranque de `dji_glasses`: contención de `g_dl_mutex`/`ProtectedDataGuard` a `t = 20 ms`, `dlclose` redundante sobre sí mismo, contención periódica de `stdio`/heap/I/O del hilo `health_writer` cada 1 s en la ventana de ~2 s, carreras sobre `FILE *g_log` y trabajo de `opendir`/`dlopen` durante `gs_gui_init`/`ew_gui_start`. Conserva intactos `main.lock`, `CRASH_LIMIT=5`, `SURVIVE_S=30` y `DISABLED`. |
| `framework/mods/Makefile` | Añadido `LOADER_LDFLAGS := $(LDFLAGS) -Wl,-z,global -Wl,-z,nodelete` únicamente en la regla `$(LOADER)` (`libwtfg3_loader.so`). | Fija `DF_1_GLOBAL \| DF_1_NODELETE` en `DT_FLAGS_1`, que el `linker64` de la G3 procesa de forma nativa en `soinfo::prelink_image()` (`0x16ba4`): expone de verdad `wtfg3_health_signal` a `dlsym(RTLD_DEFAULT)` sin `dlopen`/`dlclose` extra y fija la biblioteca contra descarga prematura. |
| `framework/mods/loader/test_loader.c` | Añadidas 20 aserciones nuevas en `test_self_lib_stability_helpers()` (total 59/59). | Cubre guarda de `/proc/self/exe`, parseo/clamping de delay, parseadores sin `stdio` (`mods_dir` y `state`), ordenamiento en pila y equivalencia upstream `LD_PRELOAD`. |

### 4.2 Verificación ejecutada en PC (offline, sin hardware)

- ✅ **Cross-compile NDK r25c (`aarch64-linux-android28-clang -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -I framework/mods -shared -Wl,-z,global -Wl,-z,nodelete`):** **0 warnings, 0 errores.**
- ✅ **Inspección ELF (`llvm-readelf -h -d`, `llvm-nm -D --defined-only`):**
  - `ELF64`, `AArch64`, `DYN` (validado también por `g3_boot_json_install.validate_aarch64_elf()`).
  - `DT_NEEDED`: exactamente `[libdl.so]` y `[libc.so]`.
  - `DT_FLAGS`: `BIND_NOW`; `DT_FLAGS_1`: **`NOW GLOBAL NODELETE`**.
  - Símbolos dinámicos exportados definidos (exactamente 3): `wtfg3_frames_flowed`, `wtfg3_health_active`, `wtfg3_health_signal`.
- ✅ **Auditoría de desensamblado aarch64 (`llvm-objdump -d`):**
  - Confirmado que ninguna función del camino `self_lib` (`loader_self_lib_worker`, `self_lib_log`, `self_lib_health_writer`, `self_lib_write_frames_once`) llama a `fopen`, `fclose`, `fprintf`, `vfprintf`, `fputc`, `fflush`, `fgets`, `sscanf`, `strdup`, `free`, `qsort` ni `sleep`.
  - Confirmado que `__aarch64_swp4_acq_rel` hace fallback seguro a `ldaxr`/`stlxr` (ARMv8.0-A) cuando `init_have_lse_atomics` aún no se ha ejecutado.
- ✅ **Tests unitarios y de regresión:**
  - `test_loader.c` (`gcc -O2 -Wall -Wextra -Werror`): **`test_loader: OK (59 checks passed)`** (incluyendo equivalencia `LD_PRELOAD`).
  - `python framework/inject/g3_boot_json_install.py --selftest`: **`OK (30 checks passed)`**.
  - `python framework/mods/host/test_field_health.py`: **`OK`**.
  - `python framework/mods/host/mod_toggle.py --self-test`: **`OK`**.
  - `python framework/mods/tools-dev/check_repo.py staged --strict`: **`OK`**.

### 4.3 Instrucciones para recompilar y re-probar en hardware (coordinador / Felipe)

1. **Recompilar `libwtfg3_loader.so`** (usar `make loader` en `framework/mods/` con NDK r25c/r27c, o directamente):
   ```powershell
   C:\Android\ndk\android-ndk-r25c\toolchains\llvm\prebuilt\windows-x86_64\bin\aarch64-linux-android28-clang.cmd `
     -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -I framework\mods `
     -shared -Wl,-z,global -Wl,-z,nodelete `
     -o framework\mods\build\libwtfg3_loader.so framework\mods\loader\loader.c
   ```
   Verificar con `llvm-readelf -d framework\mods\build\libwtfg3_loader.so` que aparece `FLAGS_1: NOW GLOBAL NODELETE`.
2. **Re-probar en G3 limpia (0 mods)** limpiando antes `/data/local/tmp/wtfg3/DISABLED`, `state` y `loader.log` (o mediante `Test-LoaderOnHardware.ps1`).
3. **Qué esperar en `/data/local/tmp/wtfg3/loader.log` si el fix tiene éxito:**
   ```text
   [<epoch> +500ms] === wtfg3-mods loader start, pid <PID>, mode=self_lib ===
   [<epoch> +5000ms] self-lib: post-init settle complete, scanning mods
   [<epoch> +5001ms] mods dir: /vendor (source=fallback)
   [<epoch> +5002ms] mods loaded: 0
   [<epoch> +35002ms] crash-guard: boot marked clean after 30s (frames=0)
   ```
   Y en `/data/local/tmp/wtfg3/state`: `unclean=0`, `crashes=0`, sin archivo `DISABLED`, con la UI de `dji_glasses` estable y receptiva desde el primer arranque.
4. **Si aun así ocurriese un reinicio:** el crash-guard sigue armado desde `+500ms` (5 strikes → `DISABLED` → stock) y las marcas monotónicas `+<ms>ms` indicarán con precisión si el corte ocurrió antes de `+5000ms` (ventana de init sin escaneo de mods) o después, para acotar el siguiente paso (y en ese caso conviene capturar `logcat` / `/data/tombstones` / `dmesg`).

---

## 5. Commits

| Hash | Asunto |
|---|---|
| `adaff04` | `docs(loader): document G3 self_lib stability forensic analysis` |
| `ed89ec9` | `feat(loader): add zero-stdio self_lib helpers and unit tests` |
| `504b04c` | `fix(loader): stabilize G3 self_lib startup in dji_glasses` |
| *(HEAD)* | `docs(loader): record implementation, verification, and commit log` |


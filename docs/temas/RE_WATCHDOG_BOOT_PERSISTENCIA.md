# RE del watchdog ADB y la persistencia en el arranque (the third-party framework / Goggles 3)

> **Pregunta resuelta:** ¿qué comprueba el watchdog ADB en el ARRANQUE para decidir si
> restaura/permite ADB, y por qué (según el cold-test previo) escribir `adb.conf=persistent=1`
> "no sobrevivió" al reboot? Reversado del binario, no inferido por strings.
>
> Fecha: 2026-12-04. Convención de rigor: `✅ Confirmado` (con ruta/offset/evidencia) ·
> `🟡 Hipótesis/Parcial` · `❌ Descartado`.
> Complementa (no repite) a [`ADB_PERSISTENCIA_GOGGLES3.md`](ADB_PERSISTENCIA_GOGGLES3.md),
> `THIRD-PARTY_TREE_INDEX.md` y `THIRD-PARTY_PLUGINS_ARQUITECTURA.md`.

---

## 0. Veredicto (TL;DR)

- `✅ El mecanismo de persistencia por archivo SÍ funciona a nivel de `the third-party framework-device-access`.**
  El propio log del dispositivo (`var/log/device-access.log`) registra un arranque real, posterior
  a escribir `adb.conf=persistent=1`, en el que `the third-party framework-device-access boot` ejecutó
  `set sys.usb.config=rndis,mass_storage,bulk,acm,adb rc=0` → `result=0`. Es decir, **el boot
  restauró ADB persistente** y el watchdog NO lo revirtió. Esto **afina/contradice** la conclusión
  previa "escribir adb.conf no basta" (ver §7).
- `✅ Qué valida el watchdog en runtime:` el flag `/dev/.the third-party framework_adb_authorized`, cuyo formato es
  **`VA1 <boot_id> <0|1>`** (42 bytes). El "`uuid`" **es el `boot_id` del kernel**
  (`/proc/sys/kernel/random/boot_id`), **no** un uuid secreto ni una firma/HMAC. El watchdog
  (`aw_run`) solo deja ADB en paz si `va_read(boot_id_actual) == 1`; si detecta `adb` en la
  composición sin flag válido, reinicia `setup_usb` (`ctl.start`) que en producción revierte a
  stock. **No hay criptografía en el flag.**
- `✅ Qué valida `the third-party framework-device-access boot`:` lee el flag con el `boot_id` actual; si **falta**
  (tmpfs recién arrancado → `ENOENT`, devuelve `-2`) consulta `read_persistent()` =
  `strstr(adb.conf,"persistent=1")`. Con `persistent=1`, **re-sella el flag** para el `boot_id`
  de ESTE arranque (`va_write`) y aplica la composición `...,acm,adb`. Por eso el watchdog, que
  corre después, ve `va_read==1` y acepta ADB.
- `✅ Qué hay que escribir para que ADB persista:` **solo** `persistent=1` en
  `/blackbox/system/the third-party framework/etc/adb.conf` (partición persistente). **No** sirve ni hace falta
  pre-escribir el flag `/dev/.the third-party framework_adb_authorized` (es tmpfs y está atado al `boot_id`; lo
  recrea `the third-party framework-device-access boot` en cada arranque). La condición indispensable es que la
  **cadena de boot de the third-party framework ejecute `the third-party framework-device-access boot`** (ver §5 y §6): the third-party framework no en
  safe-mode, `boot-attempts ≤ 2`, y `lifecycle`/`services` OK.
- `🟡 Por qué el cold-test dio ❌:` no fue una reversión del watchdog (el log lo desmiente). Las
  causas probables son ambientales/de medición: `/blackbox` al 100 % (impedía escrituras y podía
  tumbar el boot de the third-party framework a safe-mode) y/o observación del host demasiado temprana (ADB aparece
  **tarde** en el arranque, tras montar `/blackbox` y correr el handoff) y/o re-enumeración RNDIS
  confundiendo al driver del PC. Ver §7.

---

## 1. Metodología y herramientas

- `❌ REA (MCP):` `open_binary` reconoce el ELF `arm64` pero **ningún proveedor de análisis**
  (ghidra/hopper/ida) está disponible en Windows para `arm64` → `list_procedures`/pseudo-código
  fallan con `provider_unavailable`. Confirmado en esta sesión.
- `❌ objdump (msys2/ucrt64):` no trae backend `aarch64` (`architecture: UNKNOWN!`). Solo sirvió
  para cabeceras.
- `✅ Herramienta usada: Ghidra 12.1.4 headless` vía el harness del repo
  `scripts/Invoke-GhidraHeadless.cmd` + `scripts/ghidra/DecompileFunctions.java` (decompila por
  nombre exacto; marcador `DECOMPILE_OK`). Proyecto en `REA-QWEN/work/ghidra-projects/watchdog-boot`
  (carpeta ignorada). Símbolos presentes (binarios **no stripped**) → nombres de función reales.
- `✅ Apoyo:` `nm` (tabla de símbolos), `strings -a -t x` (offsets de literales), `cat`/`grep` de
  scripts e init.rc del dump, y los **logs de runtime del propio dispositivo** (`var/log/*`), que
  resultaron ser la evidencia más concluyente.
- Binarios (READ-ONLY, en `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/`):
  `libexec/the third-party framework-device-access` (sha256 `949b572c…`), `sbin/pluginloaderd` (sha256 `c07fed1b…`).

> Nota de offsets: Ghidra mapea la imagen en base `0x100000`. Debajo cito el **offset de archivo**
> (el que da `nm`, p. ej. `main @ 0x2ce4`); en Ghidra aparece como `0x102ce4`.

---

## 2. El flag runtime `/dev/.the third-party framework_adb_authorized` (formato y validación)

`✅ Confirmado (desensamblado de `va_read`/`va_write`).` Idéntico en los dos binarios
(`the third-party framework-device-access` y `pluginloaderd`, que comparte la misma `va_read @ 0x112098`).

- **Formato exacto:** `VA1 <boot_id> <estado>` → `snprintf(..., "VA1 %s %d", boot_id, estado!=0)`.
  Longitud fija **42 bytes = 0x2a**. `<boot_id>` = 36 chars (`strspn` sobre `"0123456789abcdef-"`
  debe dar `0x24`=36, es decir el uuid-canónico `8-4-4-4-12`). `<estado>` = `'0'` o `'1'`
  (`(c & 0xfe) == 0x30`).
- **El "uuid" ES el `boot_id`** leído de `/proc/sys/kernel/random/boot_id`. Cambia en cada arranque.
  **No se transcribe el valor real.**
- `va_read(boot_id)` abre el flag, exige que sea **regular**, `st_mode==0` (sin bits de permiso
  especiales), **sin permisos de grupo/otros** (`st_nlink & 0x3f == 0`; artefacto de cómo Ghidra
  solapa `st_mode`/`st_nlink`, en la práctica = modo `0600`) y `st_size == 0x2a`. Luego reconstruye
  `"VA1 <boot_id_actual> "` y compara byte a byte el prefijo; si coincide y el último char es
  `0`/`1`, devuelve el estado (**0 o 1**). Devuelve **`-2` solo si el archivo no existe** (`ENOENT`),
  **`-1`** en cualquier otro caso (mismatch de `boot_id`, formato/tamaño/permiso malos).
- `va_write(boot_id, estado)` escribe `…authorized.new` (`O_CREAT|O_EXCL|O_TRUNC`, 0600), `fsync`,
  `rename` → atómico.
- `✅ Consecuencia:` un flag escrito a mano **nunca sobrevive** un reboot porque (a) `/dev` es tmpfs
  y (b) aunque sobreviviera, su `boot_id` ya no coincide (`va_read` → `-1`). El flag es estado de
  **sesión de arranque**, no un token de autorización. **No hay firma/HMAC/secreto** que validar.

---

## 3. `the third-party framework-device-access` — CLI y lógica de `main`

`✅ Confirmado (desensamblado de `main @ 0x2ce4`).` Sub-comandos:
`status | temporary | persistent | persistent-disable | disable | boot`.

- `main` lee `/proc/self/attr/current` (etiqueta SELinux) y `getuid/getgid` **solo para el log**
  (`append_log("action=%s uid=%ld gid=%ld context=%s", …)`). **No hay gate de uid/peer en el
  helper** (confirma lo ya documentado).
- Toma un lock global vía `/dev/.the third-party framework_usb_transition` (`open O_CREAT|O_EXCL…` + `flock(…,LOCK_EX)`;
  mismos chequeos de modo que el flag). Lee el `boot_id` actual (`/proc/sys/kernel/random/boot_id`).
- `iVar6 = va_read(boot_id)` y según el sub-comando:
  - **`persistent`:** `write_persistent(1)` (adb.conf) → `va_write(boot_id,1)`. (No cambia la
    composición en vivo: eso lo hará el watchdog/boot.)
  - **`persistent-disable`:** `write_persistent(0)`.
  - **`temporary`:** `va_write(boot_id,1)` → `apply_runtime_locked("rndis,mass_storage,bulk,acm,adb")`.
  - **`disable`:** `va_write(boot_id,0)` → `apply_runtime_locked("rndis,mass_storage,bulk,acm")`.
  - **`boot`** (el que corre el arranque) — **clave**:
    ```c
    if (va == -2)  uVar8 = read_persistent();      // flag ausente (tmpfs) → mira adb.conf
    else           uVar8 = (va == 1);              // flag presente y válido → su estado
    va_write(boot_id, uVar8);                      // re-sella el flag para ESTE boot_id
    if (wait_boot_usb_settled() == 0)
        apply_runtime_locked(uVar8 ? "rndis,mass_storage,bulk,acm,adb"
                                   : "rndis,mass_storage,bulk,acm");
    ```
  - `⚠️ Sutileza:` si en boot el flag estuviera **presente pero inválido** (`va==-1`, p. ej. un
    flag rancio de otro `boot_id`), entonces `uVar8=(−1==1)=0` → **boot NO pone adb aunque adb.conf
    diga persistent=1**. En un cold boot real esto no ocurre (tmpfs → `ENOENT` → `-2`), pero es un
    modo de fallo a recordar si algo recreara el flag antes del handoff.

### 3.1 `read_persistent` / `write_persistent`
- `✅ read_persistent @ 0x3514`: `open(adb.conf, O_RDONLY)`, lee ≤0x3f, `strstr(buf,"persistent=1")`.
  Ruta override por env `THIRD-PARTY_ADB_POLICY` (default `/blackbox/system/the third-party framework/etc/adb.conf`).
  **Solo busca la subcadena** → por eso el workaround de escribir el archivo a mano funciona.
- `✅ write_persistent @ 0x37e8`: crea `<conf>.tmp.<pid>` (`O_WRONLY|O_CREAT|O_EXCL`, 0600),
  `"persistent=%d\n"`, `fsync`, `rename`, `chmod 0600`. (Es el que, según sesiones previas, devolvía
  `rc=1` en ese FS; irrelevante para la lectura, que solo hace `strstr`.)

### 3.2 `print_status` — por qué `status` da falsa confianza
`✅ print_status @ 0x3140`. El JSON `{"active","persistent","usb_config","…","authorized"}`:
- `persistent` = **`read_persistent()`** → refleja únicamente que `adb.conf` contiene `persistent=1`;
  **NO** confirma que el runtime se aplicara.
- `active` = si `sys.usb.config` actual contiene el token `adb`.
- `authorized` = `va_read(boot_id)==1` (flag válido para este boot).
- `✅ Implicación:` el `status → "persistent":true` observado tras el set manual solo decía "adb.conf
  está marcado", no "ADB arrancará". De ahí la confusión del cold-test.

### 3.3 `apply_runtime_locked` y el gate de capacidad
`✅ apply_runtime_locked @ 0x3ae0`. Antes de conmutar:
- Exige que `sys.usb.config` y `sys.usb.state` sean válidos (`usb_configuration_valid @ 0x4070`)
  y **estén asentados e iguales**; si no, `"usb rejected unsettled …"`.
- Si el objetivo ya es el actual y `wait_usb_state` OK → `"usb already target config=%s"` (sin cambiar).
- `usb_init_supported @ 0x4308`: **escanea los init.rc del sistema** (`/init.rc`,
  `/system/etc/init`, `/vendor/etc/init`, `/odm/etc/init`; parser en `usb_scan_file @ 0x4734`,
  `usb_scan_dir @ 0x4f50`, rutas saneadas en `usb_safe_init_path @ 0x50e4`) y comprueba que la
  composición pedida esté **declarada** como trigger `on property:sys.usb.config=…` con el conjunto
  de funciones correcto (mapa de bits: rndis=1, mass_storage=2, bulk=4, adb=8, acm=0x10). Si no,
  `"usb init capability rejected"`.
- Conmuta: `sys.usb.config=none` → espera → `sys.usb.config=<objetivo>` → espera
  (`wait_usb_state @ 0x41c0`) + lanza un fork de "recovery" (`usb_recovery_needed @ 0x46b0`) que
  revierte si tras 10 s la composición no cuajó.
- `✅ En Goggles 3 el gate de capacidad PASA:` `system/etc/init/init.e3t.usb.rc` **declara**
  `on property:sys.usb.config=rndis,mass_storage,bulk,acm,adb` (arranca `adbd`, enlaza `ffs.adb`).
  Por tanto **el init.rc no es el bloqueo**.

---

## 4. El watchdog `aw_run` en `pluginloaderd` (runtime)

`✅ Confirmado (desensamblado de `aw_run @ 0x111210`, `aw_status @ 0x11bbb8`, `va_read @ 0x112098`).`
Familia `aw_*` = "adb-watchdog". Hilo con bucle de ~1 s (`clock_nanosleep`).

1. `✅ Activación ligada al boot_id:` al inicio lee el `boot_id`. Solo pasa a fase activa cuando
   `/blackbox/system/the third-party framework/run/gui-adopted` contiene **ese mismo `boot_id`** (compara 0x24 bytes).
   Antes de la adopción de GUI el watchdog está inactivo.
2. `✅ Estado "bueno" (stock):` lee `sys.usb.config`, `sys.usb.state`, `init.svc.setup_usb`. Si la
   composición es exactamente `rndis,mass_storage,bulk,acm`, el estado coincide y `setup_usb` está
   `stopped` → log **`adb-watchdog: stock USB confirmed`**, `aw_phase=1`, `aw_result=0`.
3. `✅ Enforcement (reversión):` si detecta el token **`adb`** en `config`/`state`, toma
   `/dev/.the third-party framework_usb_transition` (flock) y llama **`va_read(boot_id)`**:
   - **`va_read == 1`** (flag válido para este boot) → **deja ADB en paz** (corto-circuito
     `&& va != 1`). ← así persiste ADB legítimo.
   - **`va_read != 1`** y `setup_usb` no está en transición → si `attempts ≤ 2`:
     **`__system_property_set("ctl.start","setup_usb")`** y log
     **`adb-watchdog: unauthorized ADB restore attempt=%d rc=%d`**. Reiniciar `setup_usb` en
     producción vuelve a poner `sys.usb.config rndis,mass_storage,bulk,acm` → **mata ADB**.
     (`aw_phase=2/3/4` según progreso; tras 3 intentos fallidos se rinde, `aw_phase=4`.)
   - `"adb-watchdog: restore failed config=%s state=%s service=%s"` si no logra reasentar stock.
4. `✅ Caza de SSH no autorizado:` recorre `/proc`, y para servidores ssh "no autorizados"
   (`aw_ssh_server`/`aw_ssh_started`) hace `kill TERM` y luego `KILL`
   (`unauthorized ssh server pid=%d signal=TERM/KILL`).
5. `✅ aw_status` expone al socket de control `,"watchdog":{"running":…,"phase":…,"attempts":…,
   "last_result":…}}` (el mismo JSON capturado por PLB1).

`✅ Conclusión del watchdog:` se guía **exclusivamente por el flag** `/dev/.the third-party framework_adb_authorized`
validado contra el `boot_id` actual. **No lee `adb.conf`** (confirmado: `pluginloaderd` no contiene
la cadena `adb.conf`). La "autoridad persistente" vive en `adb.conf` pero solo la consulta
`the third-party framework-device-access boot`, que traduce esa decisión al flag de la sesión al arrancar.

---

## 5. Cadena de arranque (cómo llega a ejecutarse `the third-party framework-device-access boot`)

`✅`/`🟡` Secuencia (confirmado salvo donde se indica):
1. `init` (Android): `on fs`/`on boot` → `init_usb1`/`init_usb2` (crea el `usb_gadget g1` en configfs,
   monta functionfs, define las funciones incl. `ffs.adb`) → `start setup_usb`.
   (`system/etc/init/init.e3t.usb.rc`.)
2. `✅ setup_usb.sh` fija la composición inicial. **En estado producción + `secure_debug=0`**
   (lo normal en una unidad de venta): `setprop sys.usb.config rndis,mass_storage,bulk,acm` (STOCK,
   **sin adb**) y además `rm /blackbox/system/adb/*`. **No usa `persist.sys.usb.config`** (no hay
   ningún `setprop sys.usb.config ${persist…}` en los init.rc del dump). Por eso **Android por sí
   solo nunca persiste ADB** en esta cámara: siempre arranca stock.
3. `🟡 Handoff de the third-party framework:` `vendor/default.prop` añade `ro.boot.json=/vendor/lib64/the third-party framework-gui.json`;
   el arranque de DJI carga `/vendor/lib64/libthe third-party framework-boot-prep-<sha>.so`, que valida la seguridad de
   arranque (`etc/boot-permissive-pa`: `allow:29020,35808,38460`; el firmware de esta unidad es
   **38460**, en la lista → pasa) y despacha `libexec/the third-party framework-boot-handoff` → `pluginloader-boot`.
   (El único binario que referencia `boot_handoff`/`bootstrap` es `libthe third-party framework-boot-prep.so`; el punto
   exacto de carga por `ro.boot.json` queda en `THIRD-PARTY_PLUGINS_ARQUITECTURA.md`.)
4. `✅ pluginloader-boot` (script): corre `the third-party framework-device-access boot` **solo si** no hay
   `var/recovery/safe-mode`, el contador `var/recovery/boot-attempts ≤ 2`, y `lifecycle reconcile`
   + `activate_services` tienen éxito. Si algo falla 2 veces, **escribe `safe-mode` y a partir de
   ahí omite el boot de the third-party framework** (arranca stock sin adb).
5. `✅ the third-party framework-device-access boot` → §3 (lee adb.conf vía flag ausente, re-sella flag, aplica
   composición). Luego la adopción de GUI activa el watchdog, que ve `va_read==1` y respeta ADB.

---

## 6. Evidencia de runtime en el dump (lo que realmente pasó)

`✅ Fuente: `…/the third-party framework/var/log/device-access.log` (dentro del dump, READ-ONLY).` Los timestamps son
epoch; el reloj del equipo va en UTC (desfase +5 h respecto a la hora local del PC).

- Varios arranques previos (sin persistencia): `action=boot … usb already target
  config=rndis,mass_storage,bulk,acm` → en esos boots `read_persistent()` devolvía 0 (adb.conf aún
  sin `persistent=1`) → quedaba stock.
- `20:14–20:46 UTC` (contexto `u:r:su:s0` = ventana root/toolya): repetidos `action=persistent`
  (los intentos manuales que terminaron escribiendo `adb.conf`). `etc/adb.conf` quedó con
  `persistent=1`, mtime **2026-12-04 15:46 local (20:46 UTC)**.
- `✅ 20:57:14 UTC — arranque real `pid=2750` (contexto `dji_services`, NO su):`
  ```
  action=boot
  set sys.usb.config=none rc=0 previous=rndis,mass_storage,bulk,acm
  set sys.usb.config=rndis,mass_storage,bulk,acm,adb rc=0
  after request config=rndis,mass_storage,bulk,acm,adb state=rndis,mass_storage,bulk,acm,adb result=0
  ```
  Es decir: **tras persistir `adb.conf`, el siguiente boot aplicó ADB con éxito** (partiendo de
  stock que había puesto `setup_usb`). El dump (`…-160932` = 16:09 local ≈ 21:09 UTC) se tomó ~12 min
  después, con ADB disponible.
- `✅ No hay ninguna línea de reversión del watchdog` (`unauthorized ADB restore`) asociada a ese
  boot en `device-access.log`, coherente con que `the third-party framework-device-access boot` re-selló el flag
  (`va_write(boot_id,1)`) y el watchdog lo aceptó.
- `var/recovery/`: **no existe `safe-mode` ni `boot-attempts`** en el dump → the third-party framework no estaba en
  safe-mode al tomar el dump.

---

## 7. Reconciliación con el cold-test ❌ previo

El `device-access.log` **desmiente** que "el watchdog revierte en boot aunque adb.conf diga
persistent=1". El modelo correcto:

- `❌ Descartado:` que el boot valide un uuid/firma secreto del flag, o que lea otra ruta/propiedad
  (`persist.*`, etc.). No hay tal cosa (ni en `the third-party framework-device-access` ni en `pluginloaderd`).
  `read_persistent` (adb.conf, `strstr`) **sí** es lo que el boot consulta cuando el flag falta.
- `✅ Confirmado:` escribir `adb.conf=persistent=1` **es suficiente** a nivel de `the third-party framework-device-access
  boot`, y el watchdog respeta el ADB resultante porque el flag se re-sella con el `boot_id` vivo.
- `🟡 Causas probables del ❌ observado` (ambientales/medición, no lógicas):
  1. **`/blackbox` al 100 %** (ver memoria del proyecto): con la partición llena, la escritura de
     `adb.conf`, de `boot-attempts`/`boot.log` o de estado de `lifecycle` puede fallar → the third-party framework cae a
     **safe-mode** → `pluginloader-boot` **omite** `the third-party framework-device-access boot` → stock sin adb. El
     boot exitoso del log ocurrió **después** de liberar `/blackbox`.
  2. **Observación del host demasiado temprana:** ADB no está en el arranque inicial (setup_usb pone
     stock); aparece **segundos después**, al montar `/blackbox` y correr el handoff. Un `cold-test`
     que muestrea `adb devices`/composición muy pronto ve stock y concluye ❌ antes de la transición.
  3. **Re-enumeración USB:** al pasar de `…,acm` a `…,acm,adb` el equipo re-enumera; si el driver del
     PC no re-vincula la interfaz ADB (vendor 0xff) a tiempo, `adb` no "ve" el equipo aunque la
     interfaz exista.
  4. El reboot del cold-test pudo ser **anterior** a que `adb.conf` quedara realmente persistido (el
     helper `write_persistent` fallaba en ese FS; el workaround de escritura directa fue el que
     finalmente dejó `persistent=1`).

---

## 8. Qué hacer para que ADB persista (receta)

`✅ Necesario y suficiente a nivel de device-access:`
1. Dejar `/blackbox/system/the third-party framework/etc/adb.conf` con una línea que **contenga** `persistent=1`
   (basta `printf 'persistent=1\n' > adb.conf; chmod 600`; `read_persistent` solo hace `strstr`).
   Equivalente oficial: `the third-party framework-device-access persistent`.
2. **No** pre-escribir `/dev/.the third-party framework_adb_authorized` (tmpfs + atado al `boot_id`; lo recrea el boot).
3. Asegurar que la **cadena de boot de the third-party framework pueda correr** `the third-party framework-device-access boot`:
   - `/blackbox` con espacio libre (no 100 %).
   - **Borrar** `/blackbox/system/the third-party framework/var/recovery/safe-mode` si existe y poner
     `…/var/recovery/boot-attempts` a `0` (si quedó >2 por boots fallidos).
   - Que `lifecycle reconcile` y `activate_services` no fallen (si the third-party framework arranca normal, lo hacen).
4. Verificación robusta tras reboot: **esperar** a que termine el handoff (varias decenas de s),
   mirar `getprop sys.usb.config` (debe ser `rndis,mass_storage,bulk,acm,adb`) y la cola de
   `…/var/log/device-access.log` (línea `action=boot … result=0`), **antes** de concluir por
   `adb devices` del host. Re-vincular el driver de la interfaz ADB en el PC si hace falta.

`🟡 Pendiente de confirmar en hardware (requiere autorización):` re-hacer el cold-test con
`/blackbox` liberado, `safe-mode`/`boot-attempts` limpios y ventana de observación ≥60 s, mirando
`device-access.log` y `sys.usb.config` en el equipo. La predicción (respaldada por el log del dump)
es que **ADB persiste**.

---

## 9. Mapa de funciones/offsets (para el siguiente agente)

`the third-party framework-device-access` (sha256 `949b572c…`; base Ghidra `0x100000`, offsets de archivo abajo):

| Función | Offset | Rol |
|---|---|---|
| `main` | `0x2ce4` | Dispatch CLI; lock `/dev/.the third-party framework_usb_transition`; rama `boot` (§3) |
| `read_persistent` | `0x3514` | `strstr(adb.conf,"persistent=1")` |
| `write_persistent` | `0x37e8` | escribe `adb.conf` (tmp+rename+chmod) |
| `va_read` | `0x366c` | lee/valida flag vs `boot_id` (ret -2/-1/0/1) |
| `va_write` | `0x39b8` | escribe flag `VA1 <boot_id> <0/1>` |
| `apply_runtime_locked` | `0x3ae0` | conmuta `sys.usb.config` con gate de capacidad |
| `usb_configuration_valid` | `0x4070` | valida sintaxis de la composición |
| `wait_boot_usb_settled` | `0x3ee4` | espera asentamiento (30 obs.) en boot |
| `wait_usb_state` | `0x41c0` | espera `config==state==objetivo` |
| `usb_init_supported` | `0x4308` | escanea init.rc; valida composición soportada |
| `usb_scan_file`/`usb_scan_dir`/`usb_safe_init_path` | `0x4734`/`0x4f50`/`0x50e4` | parser de init.rc |
| `usb_recovery_needed` | `0x46b0` | criterio del fork de recovery |
| `print_status` | `0x3140` | JSON status (ojo: `persistent`=adb.conf) |

`pluginloaderd` (sha256 `c07fed1b…`):

| Función | Offset | Rol |
|---|---|---|
| `aw_run` | `0x111210` | **bucle del watchdog ADB** (§4) |
| `va_read` | `0x112098` | idéntico al de device-access (valida flag vs boot_id) |
| `aw_status` | `0x11bbb8` | JSON `"watchdog":{running,phase,attempts,last_result}` |
| `aw_start`/`aw_ssh_server`/`aw_ssh_started` | — | arranque del hilo / detección de ssh |
| `handle_device_access`/`device_access_action`/`device_access_context` | `0x165d4`/`0x1bdb0`/`0x1bca4` | puente RPC→helper (`device.adb.*`) |

Strings guía (offsets en `the third-party framework-device-access`): `/dev/.the third-party framework_adb_authorized` `0x1799`,
`VA1 %s %d` `0x17b4`, `/proc/sys/kernel/random/boot_id` `0x1693`,
`/blackbox/system/the third-party framework/etc/adb.conf` `0x153a`, `persistent=1` `0x15b8`,
`rndis,mass_storage,bulk,acm,adb` `0x14d8`, `THIRD-PARTY_ADB_POLICY` `0x15e8`.
En `pluginloaderd`: `adb-watchdog: stock USB confirmed`, `adb-watchdog: unauthorized ADB restore
attempt=%d rc=%d`, `THIRD-PARTY-DEVICE-ACCESS-V1\nmode=%s\n`, `--device-access-helper`.

---

## 10. Limitaciones / pendientes

- `🟡` El punto exacto en que el arranque de DJI **carga `libthe third-party framework-boot-prep.so`** vía
  `ro.boot.json` no se reversó aquí (ver `THIRD-PARTY_PLUGINS_ARQUITECTURA.md`); se asume por la evidencia
  del diff y de strings.
- `🟡` No se analizó `usb_recovery_needed`/`usb_contract_line`/`usb_function_kind` en detalle (solo
  su papel en el gate); no afectan al veredicto.
- `🟡` La confirmación final del cold-test corregido es **en hardware** y requiere autorización
  explícita (no se tocó el equipo en esta sesión).
- Evidencia de runtime citada: `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/
  var/log/device-access.log` y `etc/adb.conf`.

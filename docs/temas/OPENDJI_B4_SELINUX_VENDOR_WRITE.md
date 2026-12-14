# B#4 — SELinux stock: ¿puede root escribir /vendor y cargar un .so desde ahí?

Análisis **estático** de la política SELinux del firmware DJI Goggles 3 stock
(`e3t_zv902`, Android 9, aarch64; builds 32055/fw1400 y 38460/fw1600), **sin hardware**.
Objetivo: decidir si el instalador `g3_boot_json_install.py` puede escribir en `/vendor`,
si `dji_services` puede `dlopen()` un `.so` de mods desde ahí, y elegir un *state dir* viable.

**Veredicto (resumen):** `su`/`shell` **NO** pueden crear ni escribir `vendor_file` bajo `/vendor`
aunque hagan `remount,rw`; **solo `dji_services`** tiene `create` sobre `vendor_file`. El `.so`
debe colocarse donde `dji_services` tenga `map` (+`execute`/`execute_no_trans`): lo probado es
`/vendor/lib64` (`vendor_file`), y the third-party framework lo confirma empíricamente. Para *config/JSON/state*
(que `dji_services` solo lee/escribe) sirve `/data/dji` o `/blackbox` (`system_data_file`),
escribibles también por `su`/`shell`. `/data/local/tmp` (`shell_data_file`) es escribible por
`shell` y legible/escribible por `dji_services` (vía atributo), pero **no** por `su`.

Leyenda de estados: ✅ Confirmado (con `archivo:línea` o `dump:ruta`) · 🟡 Hipótesis/parcial ·
❌ Descartado.

---

## 0. Método y fuentes

- **Método:** *grep* sobre los `.cil` en texto (no hay `sesearch`/`seinfo` instalados en el
  equipo; **no** se instalaron — verificado con `Get-Command sesearch,seinfo` → vacío). Cada
  afirmación cita la regla CIL concreta con `archivo:línea`.
- **Fuentes stock (solo lectura):**
  - `snapshots/baseline-20261124/files/vendor/etc/selinux/vendor_sepolicy.cil` (política vendor, 2581 líneas)
  - `snapshots/baseline-20261124/files/vendor/etc/selinux/plat_pub_versioned.cil`
  - `captures/full-dump-20261204-160932/system/etc/selinux/plat_sepolicy.cil` (plataforma; **stock** pese a estar en el dump con the third-party framework — se justifica más abajo)
  - `snapshots/baseline-20261124/files/vendor/etc/selinux/vendor_file_contexts`
  - `snapshots/baseline-20261124/files/vendor/etc/file_contexts` (file_contexts **mergeado**, el que usa el sistema)
  - `captures/full-dump-20261204-160932/system/etc/selinux/plat_file_contexts`
- **Fuente empírica (the third-party framework instalado):** `captures/full-dump-20261204-160932/` (dump *con* the third-party framework).
  Se usa como *oracle* de qué funciona de verdad, marcando procedencia `dump:ruta`.
- **Política stock ⟺ the third-party framework (clave para usar el dump como fuente válida):** los binarios de
  política y file_contexts son **idénticos** entre el baseline stock y el dump con the third-party framework
  (SHA256):
  - `vendor_sepolicy.cil`: `EB24976375B9A716C0D907153ABB95A903C9BBC1082DDF592D9AA5EBF3927AD3`
  - `vendor_file_contexts`: `F536C83A2E466519D67DCFCA021E757D7B600D829B71212B0FAB1E0954C50CD9`
  - `vendor/etc/file_contexts`: `0BF945DC580FB6DBB059BFED7C8ACF28B815A22A58C92F19D8DDD17671E22C90`
  - sha256 plat+mapping: `447c1fc02c1808a6680ca6926fb5fba2a747056e3d857e4dbb9e09339718ee61`
    (baseline `precompiled_sepolicy.plat_and_mapping.sha256` == dump `plat_and_mapping_sepolicy.cil.sha256`)

  ⇒ **the third-party framework NO parchea la política ni los file_contexts**: lo que hace es *aprovechar* la política
  stock (remount + chcon + writes desde el dominio correcto). Por eso el dump sirve como evidencia
  válida de la política stock.

---

## 1. Q1 — ¿`su`/`shell` puede crear/escribir `vendor_file` bajo `/vendor` tras `remount,rw`?

**Respuesta corta: NO.** El `remount,rw` quita el *read-only* del montaje, pero la **etiqueta
SELinux** de los ficheros bajo `/vendor` es `vendor_file`, y ni `su` ni `shell` tienen regla de
`file` con `create`/`write` sobre `vendor_file`. Solo `dji_services` la tiene.

### 1.1 El super-bloque de `/vendor` es `labeledfs` (ext4)

- ✅ `plat_sepolicy.cil:77` — `(fsuse xattr ext4 (u object_r labeledfs ((s0) (s0))))`
  ⇒ el *superblock* de `/vendor` (ext4) lleva contexto `labeledfs`; los ficheros heredan/etiquetan
  vía `vendor_file` (ver Q3).

### 1.2 `su`: puede remount pero **no** tocar `vendor_file`

- ✅ `su` tiene 125 reglas `allow` en `plat_sepolicy.cil` + 2 en vendor
  (`vendor_sepolicy.cil:1389`/`:1392`, `su_28_0` → `dumlfilter_data_file_28_0`). **Ninguna** es
  para `vendor_file`, `vendor_configs_file`, `dji_vendor_file` ni `shell_data_file`
  (grep `\(allow su (vendor_file|vendor_configs_file|dji_vendor_file|shell_data_file|base_typeattr…)` → vacío).
- ✅ `plat_sepolicy.cil:10805` — `(allow su labeledfs (filesystem (remount)))`
  ⇒ `su` **sí** puede `remount` `/vendor` (rw), pero eso solo quita el RO del montaje; no da
  permiso SELinux para crear/escribir ficheros `vendor_file`.
- ✅ `su` tampoco tiene `file relabelto` sobre `vendor_file`/`system_file` (solo `filesystem remount`).
- ❌ **Conclusión Q1 (su):** `su` + `remount,rw` **no basta** para crear/escribir un fichero
  etiquetado `vendor_file` bajo `/vendor`. Falta la regla `allow su vendor_file (file (create write …))`,
  que no existe.

### 1.3 `shell`: menos aún (ni remount ni create)

- ✅ `vendor_sepolicy.cil:2292` — `(allow shell vendor_file_28_0 (file (ioctl read getattr lock map unlink link open)))`
  ⇒ `shell` puede **leer/mapear/borrar** `vendor_file` pero **no** `create` ni `write`.
- ✅ `vendor_sepolicy.cil:2290`/`:2291` — `shell` → `dji_vendor_file_28_0` `file rw` + `dir add_name`
  (sin `create`).
- ✅ `vendor_sepolicy.cil:2324` — `(allow shell labeledfs_28_0 (filesystem (mount unmount)))`
  ⇒ `shell` puede `mount`/`unmount` pero **NO** `remount` (a diferencia de `su`/`dji_domain`).
- ✅ `vendor_sepolicy.cil:2150`–`:2156` — `shell` → `system_data_file` completo (+ `dir mounton`):
  puede escribir `/blackbox`, `/data/dji`, `/data/**` (salvo `/data/local/tmp`, que es `shell_data_file`).
- ✅ `plat_sepolicy.cil:10525`–`:10528` — `shell` → `shell_data_file` completo con `create`:
  puede escribir `/data/local/tmp`.
- ❌ **Conclusión Q1 (shell):** `shell` tampoco puede crear `vendor_file`; ni siquiera remountea `/vendor`.

### 1.4 ¿Quién SÍ puede crear `vendor_file`? Solo `dji_services`

- ✅ `vendor_sepolicy.cil:1729` —
  `(allow dji_services vendor_file_28_0 (file (ioctl read write create getattr setattr lock append map unlink rename execute_no_trans open)))`
  ⇒ **único** dominio con `create` sobre `vendor_file` (verificado con
  grep `\(allow \S+ vendor_file_28_0 \(file \([^)]*create` → solo esta línea).
- Otros dominios que tocan `vendor_file` **sin** `create` (para contraste):
  - ✅ `start_dji_system` — `vendor_sepolicy.cil:2458`/`:2459` (`write`; `dir add_name`), sin `create`.
  - ✅ `dji_amt` — `vendor_sepolicy.cil:1161`/`:1164` (`dir add_name`; `file` sin `create`).
  - ✅ `kernel_28_0` — `vendor_sepolicy.cil:2075`; `vendor_init`, `dji_upgrade`
    (`vendor_sepolicy.cil:1784`/`:1785`, solo `read`).
  - ✅ `dji_glasses` — `vendor_sepolicy.cil:1253` (`map execute execute_no_trans open`), sin `create`
    (y ver Q2: el proceso `dji_glasses` corre en dominio `dji_services`, no en `dji_glasses`).

---

## 2. Q2 — ¿`dji_services` puede leer/map un `.so` bajo `/vendor/lib64` y usar `/data/local/tmp` como state dir?

**Respuesta corta: SÍ a lo primero (probado por the third-party framework). Para el *state dir*, `/data/local/tmp`
funciona para `dji_services` pero NO para `su`; la opción más robusta y compartida es
`/data/dji` o `/blackbox` (`system_data_file`).**

### 2.1 Dominio real de `dji_glasses`/`dji_blackbox` = `dji_services`

- ✅ `vendor/etc/file_contexts:654` — `/system/bin/dji_glasses → dji_services_exec`
- ✅ `vendor/etc/file_contexts:662` — `/system/bin/dji_blackbox → dji_services_exec`
- ✅ `vendor/etc/file_contexts:671` — `/system/bin/dji_glasses_ic → dji_services_exec`
  (y decenas más: `:617,637,639,640,644-647,649,651,653-655,657-660,663,664,668-674,676,678-679,681-682,686,688,690`)
- ✅ `vendor_sepolicy.cil:1742` — `(typetransition init_28_0 dji_services_exec process dji_services)`
  ⇒ al arrancar un binario etiquetado `dji_services_exec`, el proceso corre en dominio
  **`dji_services`**. Por tanto el "writer" efectivo de the third-party framework es `dji_services`
  (no `su`, no `shell`, no un dominio `dji_glasses` separado).
- ✅ `vendor_sepolicy.cil:2` — `(typeattributeset dji_domain (… dji_services dji_glasses …))`
  (ambos ∈ `dji_domain`; `su`/`shell` **no** están).

### 2.2 `dji_services` puede mapear/ejecutar un `.so` en `/vendor/lib64` (`vendor_file`)

- ✅ `vendor_sepolicy.cil:1729` — `dji_services` → `vendor_file` incluye `map` + `execute_no_trans`
  (+ `read write create open`).
- ✅ `vendor_sepolicy.cil:1526` — `(allow dji_services vendor_file_28_0 (file (unlink link execute)))`
  ⇒ `dji_services` tiene `execute` **bare** sobre `vendor_file`.
- ✅ `vendor_sepolicy.cil:1523` — `dji_services` → `vendor_file (file (… map …))`.
- 🟡 **dlopen:** para `dlopen()` de un `.so` PIC bastan `map` (+`read`); `execute`/`execmod`
  importan en casos de text-relocations/`mprotect`. `dji_services` tiene `map`+`execute`+`execute_no_trans`
  sobre `vendor_file`, y **the third-party framework lo prueba empíricamente**:
  - `dump:meta_getprop.txt` — `[ro.boot.json]: [/vendor/lib64/the third-party framework-gui.json]`,
    `[init.svc.dji_glasses]: [running]`.
  - `dump:vendor/lib64/` contiene `the third-party framework-gui.json` (218238 B), `libthe third-party framework-boot-prep-a7aee21c….so`
    (2272080 B), `libthe third-party framework-gui-boot-1c163e69….so` (31176 B), `the third-party framework-default.prop.stock` (210 B).
  ⇒ **✅ confirmado (política + empírico):** un `.so`/JSON en `/vendor/lib64` (`vendor_file`) es
  mapeable y `dlopen`-able por `dji_services`.

### 2.3 `/data/local/tmp` como state dir: funciona para `dji_services`, **no** para `su`

- ✅ `vendor/etc/file_contexts:383` — `/data/local/tmp(/.*)? → shell_data_file`.
- ✅ `dji_services` accede a `shell_data_file` **vía atributo** (no por regla literal):
  - ✅ `plat_sepolicy.cil:5562` —
    `(allow dji_domain base_typeattr_89 (file (ioctl read write create getattr setattr lock relabelfrom relabelto append map unlink link rename quotaon mounton watch … execute_no_trans entrypoint open audit_access)))`
  - ✅ `base_typeattr_89` = `core_data_file_type` (menos `dumlfilter`) —
    `plat_sepolicy.cil` — `(typeattributeset base_typeattr_89 (and (core_data_file_type) (not (dumlfilter_data_file))))`
  - ✅ `core_data_file_type` **incluye** `shell_data_file` y `system_data_file` (verificado).
  - ✅ `dji_services` ∈ `dji_domain` (`vendor_sepolicy.cil:2`).
  ⇒ `dji_services` puede `read write create map relabelto` sobre `/data/local/tmp`.
  (Matiz 🟡: `:5562` da `execute_no_trans`+`entrypoint`+`map` pero **no** `execute` bare ni `execmod`
  sobre `shell_data_file`; para un `.so` ahí el `dlopen` podría exigir `execmod` — no trazado a fondo.
  Para JSON/config/state alcanza.)
- ❌ **`su` NO puede escribir `/data/local/tmp`:** grep de las 125 reglas de `su`
  (`\(allow su (shell_data_file|base_typeattr_89|core_data_file_type|vendor_data_file|…local…)` →
  **vacío**). `su` solo tiene reglas literales para `system_data_file` y `system_file`.
  ⇒ si el instalador corre como `su`, `/data/local/tmp` **no** es utilizable por el instalador.
- ✅ `shell` sí puede (`plat_sepolicy.cil:10525`–`:10528`, `shell_data_file` completo con `create`).
- ✅ `installd` puede relabel (`plat_sepolicy.cil:9136`, `shell_data_file relabelfrom relabelto`).

### 2.4 `/data/dji` y `/blackbox` (`system_data_file`): la opción compartida más robusta

- ✅ `vendor/etc/file_contexts:362` — `/data(/.*)? → system_data_file` ⇒ `/data/dji` es `system_data_file`.
- ✅ `vendor/etc/file_contexts:612` — `/blackbox(/.*)? → system_data_file`.
- ✅ `dji_services` → `system_data_file`:
  - `vendor_sepolicy.cil:1543`–`:1546` — `dir add_name`, `file (… map …)`, fifo, sock.
  - además `:5562`/`:5563` (vía `base_typeattr_89`) dan `read write create map relabelfrom relabelto`.
- ✅ `su` → `system_data_file` (regla literal entre sus 125) y `shell` → `system_data_file`
  (`vendor_sepolicy.cil:2150`–`:2156`, completo + `dir mounton`).
  ⇒ **`su`, `shell` y `dji_services` pueden todos escribir `/data/dji` y `/blackbox`.**
- 🟡 **matiz `.so` en `system_data_file`:** `:1544` da `map` pero **no** `execute`/`execmod`;
  `:5562` da `execute_no_trans`+`entrypoint`+`map`. Si el `.so` hubiera de living en `/data/dji`
  y `dlopen()`-arse, el chequeo `execmod`/`execute` no está claro (probable que funcione para PIC,
  pero **no probado**). Lo **probado** para `.so` es `/vendor/lib64` (2.2).
- 🟡 **`system_file` NO sirve para `.so`:** `vendor_sepolicy.cil:1548` —
  `(allow dji_services system_file_28_0 (file (read entrypoint open)))` ⇒ **sin `map`**
  ⇒ un `.so` etiquetado `system_file` (bajo `/system`, `file_contexts:188`) **no** es mapeable por
  `dji_services`. Por eso the third-party framework pone los `.so` en `/vendor/lib64`, no en `/system`.

---

## 3. Q3 — ¿Qué etiqueta recibe un fichero nuevo bajo `/vendor/lib64` y `/vendor/wtfg3`?

### 3.1 Etiquetas por file_contexts (mergeado, el que usa el sistema)

- ✅ `vendor/etc/file_contexts:302` — `/(vendor|system/vendor)(/.*)? → vendor_file`
  ⇒ **catch-all**: todo bajo `/vendor` (salvo entradas más específicas) es `vendor_file`.
  `/vendor/wtfg3` y `/vendor/wtfg3/*` **no** tienen entrada propia ⇒ caen en `:302` ⇒ `vendor_file`.
- ✅ `vendor/etc/file_contexts:306` — `/vendor/etc(/.*)? → vendor_configs_file` (config de vendor).
- ✅ `vendor/etc/file_contexts:321` — `/vendor/lib(64)?/hw → vendor_hal_file` (HALs; **no** aplica a
  `/vendor/lib64/*.so` sueltos, que caen en `:302` → `vendor_file`).
- ✅ `vendor/etc/file_contexts:188` — `/system(/.*)? → system_file`.
- ✅ `vendor/etc/file_contexts:362` — `/data(/.*)? → system_data_file` ⇒ `/data/dji` → `system_data_file`.
- ✅ `vendor/etc/file_contexts:383` — `/data/local/tmp(/.*)? → shell_data_file`.
- ✅ `vendor/etc/file_contexts:446` — `/data/vendor(/.*)? → vendor_data_file`.
- ✅ `vendor/etc/file_contexts:612` — `/blackbox(/.*)? → system_data_file`.
- ✅ `vendor_file_contexts` (11404 B) **no** tiene catch-all de `/vendor`; solo entradas específicas
  (`dji_*_exec`, `/dev/*`, `/data/vendor/wifi`, etc.). El catch-all de `/vendor` vive en
  `vendor/etc/file_contexts:302`.

### 3.2 Etiqueta por defecto del kernel al **crear** (antes de chcon/restorecon)

- 🟡 **No verificable localmente** (el dump no trae `ls -Z` ni xattrs de ficheros nuevos). En ext4
  con `labeledfs` (`plat:77`), un fichero creado **sin** `setxattr` explícito típicamente **hereda la
  etiqueta del directorio padre** (o queda con el contexto por defecto del `sb`). Por eso **no hay
  que fiarse** de la etiqueta de creación: hay que hacer `chcon`/`restorecon` explícito.
- ✅ **the third-party framework siempre hace chcon explícito** (evidencia empírica, `dump:` scripts en
  `blackbox/blackbox/system/the third-party framework/libexec/`):
  - `pluginloader-shim-manager`: `mount -o remount,rw /vendor`; `chcon u:object_r:vendor_file:s0 "$TARGET"`
    (`TARGET=/vendor/lib64/libpluginloader-shim.so`); `chcon … "$SOURCE"`; `mount -o remount,ro /vendor`.
  - `the third-party framework-gui-files`: contexts `vendor_file` + `system_file`, `security.selinux`,
    `ro.boot.json=/vendor/lib64/the third-party framework-gui.json`, `/vendor/lib64/libthe third-party framework-boot-prep-%s.so`.
  - `the third-party framework-removal`: `cp /system/etc/dji.json /vendor/lib64/the third-party framework-gui.json` +
    `chcon u:object_r:system_file:s0`; `WORK_ROOT` bajo `/data/local/tmp`.
  - `pluginloader-service-wrapper`/`-descriptor`: `u:object_r:dji_services_exec:s0`,
    `/vendor/etc/selinux/vendor_file_contexts`, `/vendor/etc/init/`.
  ⇒ **✅ confirmado (empírico):** el flujo the third-party framework = *remount rw* → *escribir* → *chcon etiqueta
  correcta* → *remount ro*. El `chcon` es imprescindible (coherente con 🟡 3.2).

### 3.3 Quién puede relabel (`chcon`) ficheros

- ✅ `dji_services` (∈ `dji_domain`) tiene `file relabelfrom relabelto` sobre
  `base_typeattr_89` (= `core_data_file_type`: `system_data_file`, `shell_data_file`, …) y
  `base_typeattr_87` (`dev_type`+`sdcard_type`) — `plat_sepolicy.cil:5552`/`:5562`.
  ⇒ puede chcon ficheros `system_data_file`/`shell_data_file` (p. ej. `/blackbox`, `/data/dji`,
  `/data/local/tmp`).
- 🟡 **`vendor_file`/`system_file` no están en `base_typeattr_87/89`** ⇒ el relabel *genérico* de
  `dji_domain` no cubre `vendor_file`/`system_file`. Aun así the third-party framework chconea a `vendor_file`/`system_file`
  con éxito (empírico) ⇒ el chcon concreto a `vendor_file`/`system_file` debe estar permitido por otra
  regla (p. ej. `dji_domain`→`dji_file_type`, o reglas específicas); **no se cerró el grep completo de
  `file relabelto`** (quedó truncado). Marca 🟡: el mecanismo exacto del chcon a `vendor_file` no está
  100% trazado, pero el **resultado** (ficheros `vendor_file` en `/vendor/lib64`) sí está probado.
- ✅ `su`/`shell`: **sin** `file relabelto` sobre `vendor_file`/`system_file` (solo `su`→`labeledfs
  remount`; `shell`→`labeledfs mount/unmount`). ⇒ ni `su` ni `shell` pueden chconear a `vendor_file`.
- ✅ `installd` puede relabel `shell_data_file` (`plat_sepolicy.cil:9136`).

---

## 4. Veredicto para el instalador `g3_boot_json_install.py`

1. **Escribir en `/vendor` como `vendor_file` requiere un writer en dominio `dji_services`.**
   `su`+`remount,rw` **no basta** (✅ 1.2): `su` remountea pero no tiene `create`/`write`/`chcon`
   sobre `vendor_file`. `shell` tampoco (✅ 1.3). Solo `dji_services` tiene `create` sobre
   `vendor_file` (`vendor_sepolicy.cil:1729`).
   ⇒ Si el instalador corre como `su`/`shell` (adb), **no puede** crear el `.so`/JSON ya etiquetado
   `vendor_file` bajo `/vendor`. O bien (a) se ejecuta el write desde un proceso `dji_services`
   (como hace the third-party framework), o bien (b) se evita `/vendor` (punto 2).

2. **Para config/JSON/state (que `dji_services` solo lee/escribe): usar `/data/dji` o `/blackbox`
   (`system_data_file`).** ✅ 2.4: `su`, `shell` y `dji_services` pueden todos escribir ahí;
   `dji_services` además puede `map`. Es la opción **más robusta y compartida**, y no exige
   remount de `/vendor` ni chcon a `vendor_file`.
   - `/data/local/tmp/wtfg3` (`shell_data_file`): viable **solo** si el instalador corre como `shell`
     (✅ 2.3: `su` no puede escribir ahí; `dji_services` sí puede leer/escribir vía `:5562`).
     Para un `.so` ahí, el `dlopen` es 🟡 (falta `execute`/`execmod` bare en `:5562`).

3. **Para el `.so` que `dji_services` hace `dlopen()`: lo probado es `/vendor/lib64` (`vendor_file`).**
   ✅ 2.2 (política `map`+`execute`+`execute_no_trans` + the third-party framework en ejecución). Un `.so` en
   `system_data_file` (`/data/dji`, `/blackbox`) tiene `map` pero `execute`/`execmod` 🟡 no trazado;
   un `.so` en `system_file` (`/system`) **no** es mapeable (`:1548` sin `map`, ✅ 2.4).
   ⇒ Si el loader stock exige el `.so` en `/vendor/lib64` (pendiente de RE de Frente 3: si
   `ro.boot.json` acepta rutas absolutas fuera de `/vendor`), entonces **hay** que ponerlo en
   `/vendor/lib64` y el write debe salir de `dji_services` (o replicar el flujo remount+chcon de
   the third-party framework desde un proceso con ese dominio).

4. **Flujo replicable (patrón the third-party framework, ✅ empírico 3.2):**
   `mount -o remount,rw /vendor` → escribir fichero → `chcon u:object_r:<tipo>_file:s0` →
   `mount -o remount,ro /vendor`. El `chcon` explícito es imprescindible (🟡 3.2: no fiarse de la
   etiqueta de creación en ext4/`labeledfs`).

**Recomendación práctica:** evitar `/vendor` para el state/config (usar `/data/dji` o `/blackbox`,
`system_data_file`) y, para el `.so`, colocar `/vendor/lib64` **solo** si el RE de Frente 3 confirma
que el loader lo exige allí; en ese caso, el write+chcon debe ejecutarse desde un proceso en dominio
`dji_services` (o equivaler su permiso), no desde `su`/`shell` a secas.

---

## 5. Commits

- `ed39933` — docs(opendji-b4): esqueleto de bitácora SELinux vendor write (B#4)
- `e71b795` — docs(opendji-b4): análisis completo Q1/Q2/Q3 + veredicto (B#4)
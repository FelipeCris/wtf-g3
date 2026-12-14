# V2 — Frente `v2-plugins` (Fase 1, análisis estático)

> Bitácora del frente **v2-plugins** del plan [`V2_ANALISIS_PLAN.md`](V2_ANALISIS_PLAN.md).
> Rigor: `✅ Confirmado` (ruta/offset) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.
> Premisa (§0 del plan): v2 se caracteriza en sus propios términos; v1 es **solo contraste**.
> Sin hardware: todo sale de los volcados (`captures/`, ignorada por git).

## Fuentes
- **Fuente de verdad desde 2026-12-12 (plan §3b):** volcado limpio de **nuestra** unidad con
  **nuestra** v2 `captures/clean-v2-20261212/` (ignorado): `tree/` = `/blackbox/system/the third-party framework`
  (386 archivos), `cv2/run/` (instantánea tmpfs), `cv2/proc/` (cmdline+maps), `cv2/meta/`
  (`ls-RZ.txt` con modos+contextos, ps, mount). Manifiesto en git:
  [`clean-v2-20261212.manifest.txt`](clean-v2-20261212.manifest.txt).
- Contraste del **instalador oficial**: `captures/framework-V2/blackbox/system/the third-party framework/` (448 archivos;
  unidad del tercero instalada por pc-link). Ya no es molde.
- V1 (contraste): `captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/` (447 archivos).
- Proyecto Ghidra exclusivo del frente: `captures/ghidra-v2-plugins/` (ignorado).

## Estado
- 🟡 Iniciado (2026-12-11). Lectura de contexto hecha: plan §0–§8, sesión ADB V2 §6–§14,
  bundle V2, RE v1 de pluginloaderd/shim/elf-signature/instalador sellado.
- 🟡 2026-12-12: luz verde con cambio de fuente al volcado limpio. H1–H3 siguen valiendo
  (bin/lib/libexec/share idénticos bit a bit, plan §3b). Continúa desde H4.

## 1. Hallazgos (orden cronológico)

### H1. El modelo "disabled/on-demand" NO es una divergencia v1→v2 del framework  `✅`
- El volcado **v1** (0.3.239, `full-dump-20261204-160932`) ya tiene **exactamente** el mismo
  `var/state/enabled/` = `{bulk, goggles-ui, log-tcp}` (sha256 vacío `e3b0c442…`, mismos 3
  nombres) y las mismas semillas `var/state/runtime/{analog-video,font-engine}` (+`.lock`).
  `runtime/analog-video` es **byte-idéntico** en v1 y v2 (sha256 `e96f0691bc79…`).
- `run/preload/dji-glasses.list` es **idéntico** en v1 y v2 (sha256 `61a83aafce67…`) y lista
  los **3** `.so` (font-engine, goggles-ui, analog-video) aunque los features no estén en `enabled/`.
- ⇒ El modelo `enabled/preload` que dejaba el toggle inerte venía de **nuestro motor de
  instalación** (`install-the third-party framework.ps1`), no del framework v1 del tercero. Corrige la lectura del
  plan §4 ("divergencia v1→v2"): es el diseño del framework en **ambas** versiones.

### H2. Quién decide la precarga: `pluginloader-lifecycle` (`generate_preloads`)  `✅`
- `libexec/pluginloader-lifecycle` es un **script sh** (1174 líneas), **idéntico** en v1 y v2.
- `generate_preloads()` (L512–L550) hace dos pasadas:
  1. por cada marcador de `var/state/enabled/<id>` → `validate_plan` → fila en `<service>.rows`;
  2. por cada `share/plugins/<id>/runtime.plan` **con `runtime_control=1`**, sin marcador en
     `enabled/` y sin `var/state/boot-disabled/<id>` → también lo añade al plan.
  Comentario literal (L527–L528): *"Runtime-off libraries still register their inert adapter at
  boot. The old enabled marker is retained solely as the first-migration preference."*
- `analog-video` y `font-engine` tienen `runtime_control=1`, `kind=feature`, `type=preload`,
  `service=dji-glasses` (orden 90 y 40); `goggles-ui` es `kind=system`, orden 50, sin
  `runtime_control`. ⇒ los features **siempre** se precargan en `dji_glasses` (salvo
  `boot-disabled/`), y el encendido/apagado real **no** lo decide `enabled/`.
- `safe-enable`/`safe-disable` en el script fallan a propósito con *"user enable requires Core
  runtime acknowledgement"* (L1106–L1108, L1127–L1129): la activación de usuario la gestiona
  **Core** (`pluginloaderd`), no el script.
- El marcador `enabled/<feature>` solo cambia `list/status/inventory` (`state=enabled`) y la
  primera migración de preferencia ⇒ por eso con marcador aparecía el toggle "enabled" pero
  inerte. `boot-enable/boot-disable` de un feature runtime-control solo tocan
  `var/state/boot-disabled/<id>` + `reboot-required`.

### H3. `pluginloaderd` v2 (0.3.243) = v1 (0.3.239) en código  `✅`
- Misma tabla de símbolos (112 funciones, mismas direcciones), mismo tamaño (135368 B) y
  **flujo de instrucciones idéntico** (`llvm-objdump -d`, 22436 instrucciones, 0 diferencias de
  mnemónico). Las 13293 diferencias de bytes son el pool de `.rodata` reordenado + la cadena de
  versión (`{"protocol":1,"loader_abi":1,"version":"0.3.243"}`).
- Igual de idénticos (sha256): `pluginloader-bulk`, `pluginloader-log-tcp`, `libpluginloader.so`,
  `libpluginloader-shim.so`, `pluginloader-service-wrapper`, `pluginloader-lifecycle`,
  `pluginloader-service-descriptor`, `pluginloader-elf-signature`.

### H4. Volcado limpio: el estado de plugins y la base opkg son los del dump, sin ejecutar scripts  `✅`
- Mismo sha256 en limpio y framework-V2: `var/opkg/status` (`a33c1a1198e4…`), los 33 archivos de
  `var/opkg/info/*`, `var/state/runtime/{analog-video,font-engine}`, `var/state/font-engine.conf`,
  `var/state/font-engine-active/manifest.record`, `var/state/font-engine-metadata/{index,settings}.json`.
  `var/state/enabled/` = `{bulk, goggles-ui, log-tcp}` (vacíos). Único estado distinto:
  `etc/plugins/analog-video.state` (`11da91b8…` limpio vs `43e2c1e0…` tercero; lo reescribe el plugin).
- ⇒ Nuestra copy-install (`install-the third-party framework.ps1` + post-paso on-demand de `install-the third-party framework-v2.ps1`) trae la
  base opkg **como datos** (status/info copiados) pero **no ejecuta** ningún `preinst/postinst`.
  Con eso basta para que la v2 funcione: `pluginloader-lifecycle`/`pluginloaderd` leen
  `share/**/runtime.plan` + `var/state/*`, no necesitan que opkg haya corrido.
- `run/preload/dji-glasses.list` limpio (`cv2/run/preload/`) lista los 3 `.so` (font-engine,
  goggles-ui, analog-video) sin marcador `enabled/` de los features ⇒ confirma H2 en vivo: la
  precarga de features `runtime_control=1` es incondicional. `modules.list` = `bulk`, `log-tcp`.
- `var/log/preload-shim.log` limpio: el shim carga los 3 `.so` en `dji_glasses` en cada arranque
  (y solo goggles-ui en los demás procesos). `gui-boot.log` llega a `phase=usb-ready` (arranque sano).

### H5. `etc/bulk.token` lo crea el **postinst de opkg**, no `pluginloader-bulk` ⇒ broker bulk caído en la limpia  `✅`
- Limpio: no existe `etc/bulk.token` y `cv2/run/bulk.status` = `state=token-error result=6`;
  `tree/var/log/bulk.log` = *"bulk token is missing or too short"* (2 arranques);
  `bulk-control.log` = *"transport exited during startup"*. En framework-V2 (con token) el mismo
  binario registra *"DUSS bulk transport ready"*.
- Quién lo genera: `var/opkg/info/pluginloader-bulk.postinst` — si `etc/bulk.token` no existe o está
  vacío: `dd if=/dev/urandom bs=24 count=1 | busybox base64 > etc/bulk.token; chmod 0600`.
  `sbin/pluginloader-bulk` solo lo **lee** (cadenas: `bulk token is missing or too short`,
  `token-error`, `request_has_token`; sin `urandom`). ⇒ ❌ **Descartado** lo escrito en
  `INSTALL_THIRD-PARTY_UI_OTRAS_GAFAS.md` ("el destino genera el suyo al arrancar `pluginloader-bulk`").
- Impacto: sin token el broker USB PLB1/DUSS (`0x3f:0x7f`) no arranca ⇒ la app de escritorio/web
  del framework no puede hablar con `pluginloaderd` por USB. **No** afecta al vídeo, OSD, fuentes ni
  menú en gafas (todo funcionó en la limpia). Es el único servicio degradado por no correr postinst.
- Para el instalador limpio (§5): replicar solo ese paso (token aleatorio **generado en el
  dispositivo**, 0600 root:root) — nunca copiarlo de otra unidad. Ver H7.

### H6. Modos/contextos reales de la limpia (fuente `cv2/meta/ls-RZ.txt`)  `✅`
- Todo `system_data_file:s0` salvo `var/originals/dji_glasses` (`dji_services_exec`) y
  `var/originals/dji_upgrade` (`dji_upgrade_exec`).
- 0600: `var/state/runtime/*` (+`.lock`), `var/state/font-engine.conf`,
  `font-engine-active/manifest.record`, `font-engine-metadata/*.json`,
  `etc/plugins/analog-video.{state,s2.lock}`, `etc/goggles-ui-{audio,warnings}.conf`, `etc/ui-design.json`.
- 0700: `var/state/runtime/`, `var/cache/resource-io/{,objects,slots}`, `var/originals/`, `run/` (+subdirs).
- **0755** (difiere de lo medido en la unidad del tercero, plan §5 = 0700): `var/state/`,
  `var/state/enabled/`, `font-engine-active/`, `font-engine-metadata/`, `var/opkg/`, `var/security/`.
  `slot-{1,2}.font` 0644. ⇒ esos dirs en 0755 **no rompen** nada (la limpia funciona); el 0700 del
  tercero no es requisito. `etc/plugins/analog-video.state` es 0600 en la limpia y 0644 en el
  tercero: ambos funcionan (no es requisito).

### H7. Artefactos del instalador oficial (pc-link/sellado): qué son y quién los lee  `✅`
Contraste: `captures/framework-V2/blackbox/system/the third-party framework/var/{install,recovery}/` (ausentes en la limpia).
- `var/install/archive/<sha256>.the third-party frameworkbundle` ×4 (1,0 / 2,6 / 4,2 / 74,9 MB): bundles sellados ya
  procesados (ciclo `inbox → processing → archive|quarantine`, `the third-party framework-package`). Tamaños/nombres en
  el árbol del tercero; no se suben.
- `var/install/receipts/pluginloader-<pkg>.sha256` ×7: una línea sha256 por paquete opkg instalado
  (`the third-party framework-package`: `receipt_matches`/`pending_receipt_matches`/`clear_pending_receipt`). Sirve para
  reconocer reinstalaciones/actualizaciones de un mismo paquete dentro del flujo sellado.
- `var/install/status.json`: `{"state":"succeeded","package":"sealed-….the third-party frameworkbundle","sha256":…,"code":0,"time":…}`
  — resultado de la **última transacción** de paquete. Lectores: `libexec/the third-party framework-core-restart`
  (`after-package`: espera `succeeded|failed` hasta 180 s y luego prepara reinicio) y
  `libexec/the third-party framework-upgrade-guard` (`after-package`: idem, sale en 0 si `pluginloaderd` no corre).
  Ambos solo se invocan desde `pluginloader-core.postinst` ⇒ **solo importan durante una
  transacción opkg**; en el arranque normal nadie los lee.
- `var/install/install.lock`, `var/install/{inbox,processing,quarantine,sealed}/`: espacio de trabajo
  de `the third-party framework-package`/`the third-party framework-sealed-installer` (`sealed/%s.update` lo usan `the third-party framework-update` y
  `pluginloaderd`). Vacíos en reposo.
- `var/recovery/pc-link-install` (`VPLI1`, 161 B): registro de la sesión de instalación por PC —
  id de sesión, release (`the third-party framework-core-0.3.243-38460-recovery-20261209-stable`), hash de cápsula y
  preferencia USB `kept`. Lo escribe/lee `libexec/the third-party framework-pc-link-install` (comandos
  `goggles-ui.usb.pc-link.install.{prepare,restore}`, `remove`). `the third-party framework-removal` (L436–L441) solo
  llama `the third-party framework-pc-link-install remove` **si existe**; sin él salta el paso
  (`restore-pc-link-preference`) y sigue ⇒ coherente con el desinstalador validado en HW.
- `etc/pc-link-install.capability` (`enabled=1`) sí está en la limpia (viene del dump; es un flag de
  capacidad, no estado de sesión).
- ⇒ **Por qué nuestra copy-install no los necesita:** son la bitácora y el área de trabajo del
  canal de instalación oficial (bundle sellado por USB + opkg), consultados solo durante esa
  transacción o en la desinstalación (opcional). La limpia arranca y funciona sin ninguno (§3b).

### H8. Qué hacen los `postinst` que la copy-install no ejecuta y cómo queda cubierto  `✅`/`🟡`
Fuente: `tree/var/opkg/info/*.postinst` (idénticos al dump del tercero).
| Paso postinst | Produce | Copy-install |
|---|---|---|
| `mkdir/chmod` comunes (todos) | `var/{state/enabled,log,recovery,opkg/*,install/*}`, `etc/keys` 0700, `run` 0700 | ✅ dirs del dump + `mkdir` del motor; `var/install/*` no hace falta (H7) |
| `bulk`: token | `etc/bulk.token` 0600 aleatorio | ❌ **no cubierto** ⇒ H5 |
| `core`: `pluginloaderd --provision-settings` / `--provision-preferences` | `etc/goggles-ui-{audio,warnings}.conf`, `etc/ui-design.json` (cadenas en `sbin/pluginloaderd`) | ✅ copiados del dump (8192 B, 0600) |
| `core`: `the third-party framework-update provision` | estado bajo `/blackbox/system/the third-party framework-update` | 🟡 fuera del árbol volcado; sin síntoma |
| `core`: `the third-party framework-security status` | `var/security/` (device.id) | 🟡 `var/security/` vacío en la limpia; sin síntoma |
| `core`: enlaces de arranque `boot_handoff.sh` / `boot.d/50-pluginloader.sh` | solo si **no** existe `etc/boot-entry` | ✅ `etc/boot-entry` = `gui-v1` (del dump) ⇒ el oficial tampoco los crea; arranque = frente v2-system |
| `core`: `the third-party framework-core-restart after-package`, `the third-party framework-upgrade-guard after-package` | reinicio tras transacción | ✅ sustituido por el reinicio del motor; upgrade-guard arranca igual (`run/upgrade-guard.status` `ready=1`) |
| `standard`: `lifecycle enable {bulk,log-tcp,goggles-ui}` | marcadores `var/state/enabled/*` | ✅ marcadores del dump |
| `font-engine`: `--provision-plugin-settings font-engine`, `font_converter --provision-state`, `the third-party framework-resource-io --provision-slots` | `var/state/font-engine.conf`, `font-engine-{active,metadata}/*`, `var/cache/resource-io/{objects,slots}` | ✅ copiados + dirs 0700 del motor (8/8 hooks en `events.ndjson`) |
| `analog-video`/`goggles-ui`/`log-tcp`: `lifecycle refresh` si hay `run/package-refresh/<id>` | refresco en caliente | ✅ innecesario: se reinicia |

### H9. Mapa de procesos en la limpia: `pluginloaderd` = servicio de comandos; bulk/log-tcp no corren  `✅`/`🟡`
Fuente: `cv2/proc/{978,2097,3037}.{cmdline,maps}`, `cv2/meta/ps.txt`.
- `dji_glasses -g -f` (978): mapea `libpluginloader-shim.so`, `libpluginloader.so`, `libgoggles_ui.so`,
  `libfont_engine.so`, `libanalog_video.so` ⇒ todo el runtime de plugins vive en `dji_glasses`.
- `pluginloaderd` (2097, sin args): **no** mapea ningún `.so` del framework (solo su ejecutable) ⇒
  es el servicio de comandos (`run/control.sock` `srw-rw----`), no anfitrión de plugins. Coincide con
  [[pluginloaderd-command-service-layers]] y con el RE v1 (código idéntico, H3).
- `the third-party framework-analog-host --serve` (3037, hijo de 978) + 6 hijos: mapea `libpluginloader.so`,
  `libanalog_loader.so`, `libanalog_video.so`.
- ✅ `pluginloader-bulk` **no** está en `ps` (cayó por H5). 🟡 `pluginloader-log-tcp` tampoco:
  `modules.list` lo incluye y `20-log-tcp.start` lo lanza con `--bind 192.168.60.2` (RNDIS) en
  segundo plano con salida a `/dev/null`; sin log propio no se sabe si falló el bind o nunca se
  lanzó. Pendiente Fase 2.

### H10. Diff v1 (0.3.239) → v2 limpia (0.3.243), árbol completo sin `run/` ni `var/log/`  `✅`
Método: sha256 de cada archivo de `full-dump-20261204-160932/.../the third-party framework` vs `clean-v2-20261212/tree`.
Resultado: **345 idénticos**, 28 distintos, 46 solo en v1, 1 solo en v2.
- **Solo en v1 (46)** = estado/artefactos del tercero, ninguno de código: `var/install/*` (6 bundles,
  7 receipts, `status.json`, lock), `var/recovery/pc-link-install*`, `etc/bulk.token`,
  `var/security/device.id`, `var/cache/{font-engine/previews,resource-io/slots}/*`, 9 `*.lock`.
- **Solo en v2 (1):** `include/pluginloader/bench_phase_label.h`.
- **Distintos — versiones de paquete** (`var/opkg/status`, `*.control`, `runtime.plan`, `plugin.json`,
  `share/core/version`): core/standard 0.3.239→**0.3.243**, goggles-ui 0.3.192→**0.3.193**,
  analog-video 0.3.119→**0.3.122**, font-engine 0.5.42→**0.5.43**; bulk 0.2.22 y log-tcp 0.1.11 iguales.
  Los `plugin.json`/`runtime.plan` solo cambian la versión (comandos, `runtime_control`, servicio y
  orden idénticos) ⇒ el **modelo de provisioning no cambió** entre v1 y v2 (refuerza H1/H2).
- **Distintos — binarios (7):** `libgoggles_ui.so`, `libanalog_loader.so`, `libanalog_video.so`,
  `libfont_engine.so`, `libexec/the third-party framework-analog-host` (126 456→128 136 B), `libexec/the third-party framework-gui-files`
  (27 384→34 480 B), `bin/the third-party framework-pip-camera` (47 768→28 472 B); `sbin/pluginloaderd` solo por cadena
  de versión (H3). Fuentes `share/fonts/*` y tema nativo **idénticos**.
- **Distinto — script `libexec/pluginloader-boot`** (único cambio de comportamiento del core): v2 añade
  `aircraft_link_live()` — si el proceso del servicio stock tiene hilos `WL_strm_to_vdec` o
  `WL_prot_recv_ta` (enlace de vídeo con aeronave vivo), **no reinicia** el servicio para inyectar
  la precarga: hace `start` y registra *"%s is serving a live link; deferring preload restart"* en
  el boot log; la inyección queda para el siguiente arranque sin enlace. Comentario del script:
  reiniciar con enlace vivo dejaba al media server con timing por defecto (observado en O4: 25 fps
  en vez de 50). Relevante para v2-system (boot hook) — publicado en plan §6.
- **Distinto — `var/opkg/info/pluginloader-core.list`:** v2 registra también modos de directorios
  (`/blackbox/system/the third-party framework 040700`, `bin`/`etc`/`libexec` `040700`, `lib`/`share` `040755`); el
  `postinst` los deja luego en 0755 (`chmod 0755 the third-party framework bin sbin libexec etc`). Solo metadatos opkg.
- Estado distinto esperable: `etc/goggles-ui-audio.conf`, `etc/ui-design.json`,
  `etc/plugins/analog-video.state`, `var/state/runtime/font-engine` (preferencias/VFR de cada unidad).

### H11. Receta del instalador limpio v2 (copy-install, sin opkg ni pc-link)  `✅` (salvo paso 5 `🟡`)
Derivada de la limpia que funciona (H4–H9) + los `postinst` (H8). Es lo que ya hace
`install-the third-party framework.ps1` + post-paso de `install-the third-party framework-v2.ps1`, más **un** paso que falta.
1. **Código:** copiar `bin/ sbin/ lib/ libexec/ share/ include/` del payload v2 (idénticos al
   oficial, plan §3b).
2. **Config:** `etc/*` del payload **excepto** `etc/bulk.token` y los `*.lock`. Incluye
   `etc/boot-entry` (`gui-v1`, que evita los enlaces de `boot.d`), `pc-link-install.capability`,
   `keys/`, los VFR de settings (`goggles-ui-{audio,warnings}.conf`, `ui-design.json`, 0600).
3. **Base opkg como datos:** `var/opkg/status` + `var/opkg/info/*` (no se ejecutan sus scripts).
4. **Estado de plugins (modelo disabled/on-demand):**
   - `var/state/enabled/` = **solo** `bulk`, `goggles-ui`, `log-tcp` (vacíos). Nunca los features.
   - `var/state/runtime/{analog-video,font-engine}` 8192 B + `.lock` 0 B, **0600 root:root** en dir
     **0700**, `u:object_r:system_data_file:s0`.
   - `var/state/font-engine.conf` + `font-engine-{active,metadata}/*` (como en la limpia: archivos
     0600 salvo `slot-*.font` 0644; dirs 0755 sirven, H6).
   - `etc/plugins/analog-video.state` (8192 B, seed) + `analog-video.s2.lock` 0 B **0600**.
   - `var/cache/resource-io/{objects,slots}` vacíos, **0700**.
5. **`etc/bulk.token` generado en el dispositivo** (réplica exacta de `pluginloader-bulk.postinst`):
   `[ -s $V/etc/bulk.token ] || { (dd if=/dev/urandom bs=24 count=1 2>/dev/null | busybox base64 | tr -d '\r\n') > $V/etc/bulk.token; chmod 0600 $V/etc/bulk.token; }`
   — nunca copiado ni registrado en el PC. 🟡 Sin verificar en HW: esperado `run/bulk.status`
   distinto de `token-error` y `bulk-control.log` con *"DUSS bulk transport ready"*.
6. **No copiar:** `var/install/`, `var/recovery/`, `var/log/`, `var/security/`, `var/cache/*` salvo
   `resource-io` vacío, `var/originals/` (lo crea el destino), `*.lock` fuera de los del paso 4.
7. **Reinicio** (el motor ya lo hace por sysrq). `run/` es tmpfs y lo regenera el arranque
   (`preload/dji-glasses.list` con los 3 `.so`, `modules.list` = `bulk`,`log-tcp`).
- Verificación post-arranque (lectura): `preload-shim.log` carga los 3 `.so` en `dji_glasses`;
  `gui-boot.log` llega a `phase=usb-ready`; `events.ndjson` con `font-engine hook installation: 8/8`;
  `run/bulk.status` sin `token-error` (tras el paso 5).
- Simplificación posible del motor (no aplicada; decisión del coordinador): escribir directamente el
  modelo on-demand en vez de crear marcadores `enabled/<feature>` y quitarlos en el post-paso.

## 2. Pendientes para Fase 2 (captura viva, plan §7)
1. 🟡 **bulk.token:** generar el token en el dispositivo (H11 paso 5) y comprobar `run/bulk.status`,
   `bulk-control.log` (*"DUSS bulk transport ready"*) y el proceso `pluginloader-bulk` en `ps`.
2. 🟡 **log-tcp:** ¿se lanza? `ps | grep log-tcp`, `netstat -ltn | grep 9077`, y si existe la IP
   RNDIS `192.168.60.2` al arrancar (bind de `20-log-tcp.start`).
3. 🟡 **Activación on-demand de features:** registrar comandos de `pluginloaderd` (`control.sock`)
   al seleccionar fuente analógica / cambiar fuente, y cambios en `var/state/runtime/*` (mtime/md5).
4. 🟡 `var/security/device.id` y `/blackbox/system/the third-party framework-update/`: confirmar que no hace falta
   `the third-party framework-security status` / `the third-party framework-update provision` (algún comando que los exija).
5. 🟡 `aircraft_link_live()`: con dron enlazado al arrancar, buscar *"deferring preload restart"* en
   `var/log/boot.log` (relación con plugins no cargados tras un arranque con enlace).
6. Doc fuera de este frente a corregir por el coordinador: `INSTALL_THIRD-PARTY_UI_OTRAS_GAFAS.md` L78
   (afirma que `pluginloader-bulk` genera el token; ❌ por H5).

## Commits
| Hash | Asunto |
|---|---|
| `b253e9f` | docs(v2-plugins): on-demand ya existia en v1; generate_preloads precarga runtime_control=1; pluginloaderd v2=v1 en codigo |
| `32bf727` | docs(v2-plugins): fuente limpia; estado/opkg = dump sin postinst; bulk.token falta (broker caido); modos reales |
| `0bfe520` | docs(v2-plugins): artefactos del instalador oficial, cobertura de postinst y mapa de procesos |
| `a12aa8d` | docs(v2-plugins): diff v1->v2 del arbol completo; pluginloader-boot difiere la precarga con enlace vivo |
| `8787eba` | docs(v2-plugins): receta del instalador limpio v2 (H11) con el paso de bulk.token |
| `22e0a36` | docs(v2): plan §4/§5/§6 con hallazgos de v2-plugins (receta limpia, bulk.token, pluginloader-boot) |

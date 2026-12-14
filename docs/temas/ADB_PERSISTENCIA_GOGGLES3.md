# ADB en DJI Goggles 3 (`e3t_zv902`) — comunicación, activación y persistencia

> **Propósito:** referencia técnica consolidada de **cómo se comunican las gafas por USB**,
> **cómo se activa ADB** (dos mecanismos) y **cómo se hace persistente**. Reúne en un solo
> lugar lo que el log cronológico (`SESION_GAFAS_20261204.md`)
> cuenta paso a paso. Complementa a [`PROTOCOLOS_Y_FORMATOS_BINARIOS.md`](PROTOCOLOS_Y_FORMATOS_BINARIOS.md)
> (framing byte a byte) y [`ADB_LOSS_DECISION.md`](ADB_LOSS_DECISION.md) (pérdida post-the third-party framework).
>
> Rigor: `✅ Confirmado` (con evidencia/ruta), `🟡 Hipótesis/Parcial`, `❌ Descartado`.

---

## 0. TL;DR

- El `cmd_id 0x64` de **toolya** (DUML sobre MI_04/WinUSB) **✅ abre ADB con root** de forma
  **transitoria**: el dispositivo re-enumera a composición `acm,adb`, hay handshake `CNXN`
  real (banner `e3t_zv902`) y shell `uid=0`. El **watchdog de the third-party framework lo revierte en ~4–5 s**.
- La persistencia **NO** se logra escribiendo el flag `/dev/.the third-party framework_adb_authorized` (está en
  **tmpfs**, se borra en cada boot). `❌ Descartado` empíricamente (cold-test 2026-12-04).
- La persistencia **SÍ** la gobierna el helper oficial **`the third-party framework-device-access`**, que escribe
  **`/blackbox/system/the third-party framework/etc/adb.conf`** (`persistent=1`, partición persistente). En boot, el
  **watchdog** ejecuta `the third-party framework-device-access boot` → `read_persistent(adb.conf)` → reaplica
  `sys.usb.config=rndis,mass_storage,bulk,acm,adb`. `✅ RE completa` (binario desensamblado).
- **Estado `✅` CONFIRMADO EN HARDWARE (cold-test 2026-12-04, Paso 9 del log; RE previo — ver
  [`RE_WATCHDOG_BOOT_PERSISTENCIA.md`](RE_WATCHDOG_BOOT_PERSISTENCIA.md)):** escribir
  `adb.conf`=`persistent=1` **SÍ basta a nivel de `the third-party framework-device-access boot`**. El RE desmiente
  que el watchdog "revierte en boot": el watchdog (`aw_run` en `pluginloaderd`) **no lee `adb.conf`**
  (0 coincidencias de la cadena en el binario, confirmado) — solo valida el flag runtime
  `/dev/.the third-party framework_adb_authorized` (formato `VA1 <boot_id> <0/1>`, **sin cripto**) contra el `boot_id`
  vivo; `the third-party framework-device-access boot` re-sella ese flag según `read_persistent(adb.conf)` y el watchdog
  entonces **respeta** ADB. **Evidencia decisiva verificada:** el log del dispositivo
  (`var/log/device-access.log` del dump) registra un **boot real posterior** a persistir
  (`pid=2750`, contexto `dji_services`) con `set sys.usb.config=…,acm,adb rc=0 … result=0` y **sin
  línea de reversión**. El `❌` del cold-test previo fue **ambiental** (probable `/blackbox` al 100 %
  → the third-party framework a safe-mode que omite el boot de the third-party framework — ver memoria del proyecto — y/o observación del
  host demasiado temprana), no una reversión lógica. `✅` **Confirmado en hardware (Paso 9):** el
  cold-test de Felipe mostró ADB arriba **sin toolya**, `sys.usb.config`=`…,acm,adb` y
  `action=boot … result=0` sin reversión (`captures/coldtest-persist-20261204-172751/`).
  Receta completa en §8 del doc de RE.

---

## 1. Transporte USB — composiciones del dispositivo

VID `2CA3` / PID `0020` (compuesto). El dispositivo cambia de **composición** según su estado.

| Composición | Interfaces (MI) | Cuándo | ADB visible |
|---|---|---|---|
| **Normal / stock** | `MI_00` RNDIS (`usbrndis6`), `MI_02` USBSTOR, `MI_03/05/06/07` libusb, `MI_04` control | Arranque en frío sin ADB persistente | ❌ no (no hay interfaz ADB) |
| **ADB transitorio (toolya)** | `acm,adb` (interfaz vendor 0xff ADB) | ~1.7 s tras `0x64`, antes del revert | ✅ sí (`adb` ve el equipo + root) |
| **ADB persistente (the third-party framework)** | `rndis,mass_storage,bulk,acm,adb` (stock **+ adb**) | Si `adb.conf` tiene `persistent=1` | ✅ sí, en cada boot |

- **RNDIS (MI_00) y la composición `acm,adb` son excluyentes.** En transitorio solo hay `acm,adb`.
  En persistente, en cambio, se conservan todas las interfaces stock **y** se añade `adb`.
- `MI_04` es el **canal de control** (DUML/PLB1). toolya habla por ahí con backend **WinUSB**;
  the third-party framework-companion con **libusb-win32**. Se alterna con `capture-kit/set-goggles-driver.ps1`
  (reversible, usa el DriverStore; no necesita Zadig). El binding de driver **persiste por
  hardware-ID** a través de re-enumeraciones.
- La interfaz ADB (vendor 0xff) **se enlaza sola** a su driver cuando aparece; no requiere que
  toquemos MI_04 (confirmado: root obtenido con solo haber puesto WinUSB en MI_04 para toolya).

## 2. Pilas de protocolo sobre MI_04

Dos protocolos conviven en MI_04 (EP `0x04` OUT / EP `0x85` IN). Detalle byte a byte en
[`PROTOCOLOS_Y_FORMATOS_BINARIOS.md`](PROTOCOLOS_Y_FORMATOS_BINARIOS.md) §1–2.

- **DUML v1** (framing `0x55`): comandos de DJI. `cmd_id 0x64` = habilitar ADB stock (lo que
  usa toolya). `cmd_set 0x00 / cmd_id 0x2a` = transporte de logs/export.
- **PLB1** (JSON-RPC de the third-party framework, DUML `cmd_set 0x3f / cmd_id 0x7f`, eventos `0x7e`): cómo el
  companion/app habla con `pluginloader-bulk`. Cabecera `PLB1` de 24 B + JSON
  `{"v":1,"id":N,"method":"...","params":{...}}`. Transporte declarado en
  `plugin.json` de bulk: `usb_interface:4`, `host:test:0`, `host_driver:stock-dji`.

### 2.1 Familia de RPC de acceso a dispositivo
Métodos (strings de `pluginloaderd`/`the third-party framework-device-access`):
`device.access.status`, `device.access.context`, `device.adb.temporary`,
`device.adb.persistent`, `device.adb.persist.set`, `device.adb.disable`,
`device.adb.persistence.disable`, `security.authorize`, `security.challenge`.

Respuesta real capturada de `device.access.status` (`REA-QWEN/work/plb1_messages.jsonl`,
`gem/front2/plb1_unique_exchanges_redacted.json`):
```json
{"active":false,"persistent":false,"authorized":false,
 "usb_config":"rndis,mass_storage,bulk,acm","hardware":"e3t_zv902","firmware":"38460",
 "watchdog":{"running":true,"phase":1,"attempts":0,"last_result":0}}
```
`active`/`persistent`/`authorized` son campos consultables; `watchdog.running=true` ✅ confirma
que el watchdog está activo.

### 2.2 Autorización RPC (gate del transporte)
El RPC autenticado exige un **token en el dispositivo**: `/blackbox/system/the third-party framework/etc/bulk.token`
(32 B) + `request_has_token`/`g_token`/`token-error`/`security.challenge`. Sin token → rechazado.
**Nota:** como tenemos root transitorio por `0x64`, podemos saltarnos este gate y ejecutar el
helper oficial directamente (§4), sin construir el cliente PLB1 ni resolver el challenge.

## 3. Arquitectura on-device de the third-party framework (ADB)

```
pluginloaderd (135K, daemon)
   ├─ rutea PLB1 / events (control.sock)
   ├─ watchdog ADB  ── "stock USB confirmed" / "unauthorized ADB restore" /
   │                    "unauthorized ssh server pid=%d signal=KILL"  (mata adb/ssh no autorizados)
   └─ delega acciones de acceso → libexec/the third-party framework-device-access   (--device-access-helper)

the third-party framework-device-access (27K, CLI)   usage: {status|temporary|persistent|persistent-disable|disable|boot}
   ├─ read_persistent / write_persistent  →  /blackbox/system/the third-party framework/etc/adb.conf  ("persistent=%d")
   ├─ flag runtime  →  /dev/.the third-party framework_adb_authorized   (formato "VA1 <uuid-36> <estado>")
   ├─ set sys.usb.config = rndis,mass_storage,bulk,acm,adb
   └─ log → /blackbox/system/the third-party framework/var/log/device-access.log
```
- **Sin gate de peer/uid en el helper**: `getuid`/`getgid` solo alimentan el log
  (`action=%s uid=%ld gid=%ld context=%s`). Env-vars `THIRD-PARTY_ADB_POLICY` /
  `THIRD-PARTY_DEVICE_ACCESS_LOG` son overrides de ruta con default fijo, **no** rechazan la acción.
  (Los chequeos "authorized peer" están en `pluginloaderd`, no en el helper.) ✅ desensamblado.
- **Por qué el flag en `/dev` no persiste:** `/dev` es **tmpfs**; se borra en boot. El flag es
  solo el estado *runtime* que el watchdog re-evalúa. La decisión *persistente* vive en
  `adb.conf` (en `/blackbox`, persistente), que el watchdog lee en el `boot`.

## 4. Cómo activar ADB persistente (plan)

Como root (ventana del `0x64`), ejecutar el **helper oficial**:
```
/blackbox/system/the third-party framework/libexec/the third-party framework-device-access persistent
```
Equivale al RPC `device.adb.persistent` pero local y sin token. Escribe `adb.conf`
(`persistent=1`), el flag runtime con uuid/estado que el watchdog acepta, y pone la composición
con `adb`. **Reversible:** `the third-party framework-device-access persistent-disable` (o `disable`).
Verificación: reboot + `cold-test` (esperado: arranca en `...,acm,adb` y `adb devices` ve el
equipo **sin toolya**). Automatizado en `capture-kit/apply-persistent.ps1`.

> **⚠️ El helper falla al escribir; se usa escritura directa.** `write_persistent` (0x37e8) crea
> `<conf>.tmp.<pid>` con `open(O_WRONLY|O_CREAT|O_EXCL,0600)` + `rename`→`adb.conf`; en este FS
> devuelve `rc=1` **aun con `/blackbox` liberado y `rw`**. Como `read_persistent` (0x3514), que el
> watchdog usa en boot, solo hace `strstr(adb.conf,"persistent=1")`, el workaround robusto es
> escribir `adb.conf` DIRECTO como root: `printf 'persistent=1
' > adb.conf; chmod 600`.
> Automatizado en `capture-kit/set-persist-manual.ps1`. **Resultado real:** `status` →
> `"persistent":true` (setpersist-154552). Reversible: `rm adb.conf` o `persistent-disable`.

## 5. Catálogo de scripts (`capture-kit/`)

| Script | Qué hace | Toca el dispositivo |
|---|---|---|
| `set-goggles-driver.ps1` | Alterna MI_04 entre `winusb` (toolya) y `libusb` (companion) vía DriverStore. Reversible. | No (solo driver del PC) |
| `run-adb-race.ps1` | Pone WinUSB, dispara `0x64`, martillea `adb`/PnP y registra `adb-timeline.csv`/`pnp-timeline.csv`/pcap. `-MakePersistent` escribía el flag (❌ no persiste). | Sí (lectura; opcional flag) |
| `cold-test-adb.ps1` | Tras reconexión/reboot, vigila `adb devices` **y** la composición USB para distinguir flag vs driver vs persistencia. | No (solo observa) |
| `pull-core-race.ps1` | En la ventana de root, `adb pull` de `sbin`+`etc` + `getprop` (trajo `pluginloaderd`, `bulk.token`). | Sí (solo lectura) |
| `pull-device-access.ps1` | Pull mínimo: `libexec` (incl. `the third-party framework-device-access`) + `var/state` + `/blackbox/system/adb`. | Sí (solo lectura) |
| `pull-the third-party framework-mirror.ps1` | Espejo organizado de `/blackbox/system/the third-party framework` (libexec→var→árbol completo→adb). | Sí (solo lectura) |
| `apply-persistent.ps1` | **MODIFICA:** ejecuta `the third-party framework-device-access <modo>` (`persistent` por defecto) y lee de vuelta `adb.conf`/flag/log/status. Reversible con `-Mode persistent-disable`. | **Sí (escribe)** |
| `set-persist-manual.ps1` | **MODIFICA:** escribe `adb.conf`=`persistent=1` **directo** (bypass del helper, que falla por `O_EXCL`/rename) + `status` antes/después. Reversible: `rm adb.conf`. **Logró `persistent:true`.** | **Sí (escribe)** |
| `free-blackbox-bg.ps1` | **BORRA en background (nohup):** libera `/blackbox` (logs de vuelo/coredumps) para desbloquear la escritura. No toca `the third-party framework`/`adb`/`bootstrap`/`upgrade`. | **Sí (borra)** |
| `dump-all-frozen.ps1` | **MODIFICA (reversible):** `SIGSTOP pluginloaderd` (congela el watchdog) → ADB estable → `adb pull -a` completo por carpeta (reanudable `_done.txt`) → `SIGCONT`. Sonda+timer de seguridad. **La vía del backup completo con the third-party framework.** | **Sí (congela daemon)** |

Las salidas van a `captures/<session>/` (carpeta ignorada; contiene datos del dispositivo y el
`bulk.token` — **no** subir a git).

**Historia/evolución de cada script** (iteraciones, fixes y porqués): ver
[`CAPTURE_KIT_SCRIPTS_BITACORA.md`](CAPTURE_KIT_SCRIPTS_BITACORA.md).

## 6. Estado y evidencia

- Binarios recuperados: `captures/devaccess-150253/libexec/the third-party framework-device-access`
  (sha256 `949b572ca8237eb8cd6e4a7b6aacabb789d02cfbd55a5c80606ec56e51fffe74`),
  `captures/pull-core-145521/sbin/pluginloaderd`, `etc/bulk.token`.
- **Confirmado `✅` EN HARDWARE (cold-test 2026-12-04, Paso 9; RE — [`RE_WATCHDOG_BOOT_PERSISTENCIA.md`](RE_WATCHDOG_BOOT_PERSISTENCIA.md)):**
  escribir `adb.conf`=`persistent=1` **sí basta**; el watchdog **no lee `adb.conf`** y acepta ADB
  cuando el flag runtime queda re-sellado con el `boot_id` vivo por `the third-party framework-device-access boot`. El
  log del dispositivo (`var/log/device-access.log`) muestra un boot posterior a persistir
  (`pid=2750`) que aplicó `…,acm,adb` con `result=0` **sin reversión**. Las hipótesis previas
  (uuid/firma del flag, otra ruta/prop) quedan **`❌ descartadas`**. El `❌` del cold-test fue
  ambiental (`/blackbox` 100 % → safe-mode / observación temprana). **✅ Confirmado en hardware**
  (cold-test, `captures/coldtest-persist-20261204-172751/`): ADB arriba sin toolya,
  `sys.usb.config`=`…,acm,adb`, sin reversión. **Objetivo #1 (ADB persistente) cerrado.**
- **Decisión (Felipe), histórica:** en el momento de este dump se priorizó el **dump completo** con
  el root transitorio (que SÍ funciona) y se dejó la persistencia para después; en ese momento
  no había backup completo con the third-party framework (los baselines de 4.6 GB son **sin** the third-party framework). **Actualización
  posterior (mismo día, Paso 9):** la persistencia se retomó y **sí se logró y confirmó en
  hardware** (ver TL;DR §0 y §6 arriba). Hoy existen **ambos**: el dump completo
  (`captures/full-dump-20261204-160932/`, 3.9 GB, ver
  `temas/DUMP_COMPLETO_GOGGLES_THIRD-PARTY.md`) y la persistencia
  ADB confirmada. **Objetivo #1 cerrado.**

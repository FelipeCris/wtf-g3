# Verificación independiente de las capturas (2026-12-04)

**Disparador:** Felipe pidió comprobar si *todos* los análisis de las capturas de `<REPO_ROOT>\captures\` son correctos, usando subagentes que lleguen al mismo resultado por su cuenta.

**Método:** 5 agentes independientes **a ciegas** (sin ver las conclusiones previas del repo). Cada uno extrajo las afirmaciones que la documentación hace sobre su captura y las contrastó contra la evidencia primaria (pcap vía tshark, dumps Frida, flows mitm). El hallazgo central se verificó con **dos agentes de método distinto** (tshark vs parser Python) + comprobación propia.

**Resultado global:** el trabajo está **mayormente bien dirigido y sólido**; el núcleo cuantitativo coincide byte a byte. Se detectaron **2 errores reales** (uno de ellos en el hallazgo central) y **1 riesgo de sobreatribución**, ya corregidos.

---

## 1. Hallazgo central (`adb-the third-party framework-02`) — ❌ ERROR CORREGIDO

Doc previo: *"el firmware ACK-ea el `cmd_id 0x64` pero NO habilita ADB (sin interfaz, sin re-enumeración)"*.

**Evidencia primaria del bus (confirmada con tshark propio):**
- El `0x64` **NO recibió ACK DUML** en EP 0x85 (único de 24 comandos OUT sin réplica). ✅ coinciden ambos agentes.
- Pero `t=5.707s` → `GET_DESCRIPTOR` de dispositivo (**re-enumeración**); frame 655 = config nueva con interfaz **vendor 0xff = ADB**; `t=5.754s` frames 689/693 = handshake **`CNXN`** real; frame 695 = banner `adbd` de las gafas (`e3t_zv902`, `features=cmd,stat_v2,shell_v2`).
- La interfaz ADB fue **transitoria** (~1 s): el dispositivo re-enumeró de vuelta a su config original sin ADB. Cuando `adb.exe` corrió (segundos después) ya no había nada.

**Corrección:** el `0x64` **sí enciende ADB**, pero algo (probable **watchdog de the third-party framework**) lo derriba en ~1 s. No es "0x64 neutralizado". → abre vías más directas: **correr la ventana** (adb inmediato) o **neutralizar el watchdog**. Detalle completo en `SESION_GAFAS_20261204.md` (§ "VERIFICACIÓN INDEPENDIENTE").

**Nota de método:** los dos agentes a ciegas divergieron; un parser USBPcap casero (Python) reportó "sin ADB" por error de decodificación, refutado por tshark + descriptores + `CNXN` + banner. Lección: para USBPcap, usar el disector de Wireshark en afirmaciones load-bearing.

---

## 2. Familia DJI-install (`dji-originalfirm-install{,2,3}`) — ✅ SÓLIDO, 1 error menor

- **✅ Confirmado byte a byte:** distribución de endpoints (187,461 paquetes; **683.5 MB** en EP 0x85), dicotomía **install1 = exportación de logs** vs **install2/3 = flasheo** (1.41 GB / 293 MB por EP 0x04), VID/PID GG3, app = DJI Assistant 2 / DJIService, conteos Frida (66,642 dumps, 65,522 `usb_write`, 0 `usb_read`), `LOGH` ×201 (stream gafas→PC), `DUSS 0xDEAD1221` ×22,265, SN `‹sn-redactado›` en el stream. mitm = solo hosts oficiales DJI. *(valor redactado por política de privacidad; obtén el tuyo con `secrets/keyvault.py` / extracción en `secrets/README.md`)*
- **❌ Error corregido:** `LIBDUM §3` decía endpoint IN `ep132`/`EP 0x84`; **no existe tráfico en EP 0x84**, el IN real es `ep133`/`EP 0x85` (igual que the third-party framework). Corregido en `LIBDUM_PROTOCOL_CORRELATION.md` (fila §3, nota de endpoints, pendientes §4 y §6).
- **Fuera de alcance (no refutado):** framing DUML byte-a-byte y motor AES de `DJILog.dll`/`fs_usb.dll` = análisis de DLLs del PC y artefactos reensamblados, no de estos pcap.

---

## 3. Familia the third-party framework/ADB (`session-20261124-04`, `-clean`) — ✅ PLB1 real; riesgo de sobreatribución corregido

- **✅ PLB1 (framing `0x3f/0x7f`, header `PLB1`, JSON-RPC sobre DUML): confirmado en tráfico.** `dumlv1_summary.json` (0 CRC malos) + streams con `PLB1` ×139 OUT / ×127 IN; payload `PLB1{"id":1,"method":"core.status","v":1}`. 12 métodos reales observados en session-04 (`core.status`, `sealed.*`, `storage.prepare`, etc.).
- **🟡 Reetiquetado (sobreatribución):** la tabla `reltable.request_is_public` (37 métodos) y `device.adb.{temporary,persistent}` "sin auth" son **estáticos del binario `pluginloader-bulk`**, NO tráfico: `device.adb.*` = **0 ocurrencias** en ambas capturas USB. Corregido el `✅` de `SESION_GAFAS:86` a `🟡 estático`. (El resto de docs ya lo distinguía bien: `01_ESTADO_ACTUAL:68` dice "solo 12 métodos en captura".)
- **🟡 Gobierno de ADB:** `/dev/.the third-party framework_adb_authorized` es estático (RE on-device); en tráfico solo se confirma la **ausencia** de ADB durante session-04 (0 `adbd`, 0 puerto 5037), no la deshabilitación activa. `ADB_LOSS_DECISION.md` ya lo mantiene como `🟡/❌`, correcto.
- **✅ Frontend JS** (`THIRD-PARTY_FRONTEND_JS_AUDIT`/`THIRD-PARTY_WEB_FRONTEND`): confirmado como análisis estático de los bundles servidos (`adb-enabled`, `device-jobs`, `debug-support`, `core-removal`, `e3t_zv902`); autoetiquetado correctamente.

---

## 4. Capturas sin documentar — caracterizadas

- **`adb-the third-party framework-01`** → **INDEXAR.** Intento ADB **fallido previo** a corregir el driver USB. pcap (112 KB): **cero tráfico DUML** en 0x04/0x85; `toolya.log.err`: *"goggles silent on every DUML pipe"*; PnP sin cambios. Contrasta con `adb-the third-party framework-02` (post-fix). Matiza la afirmación "el comando nunca salió del PC": el pcap es *coherente* con eso pero no lo prueba al 100% (USBPcap puede no reflejar fielmente el endpoint servido por libusb-win32); lo seguro es que el intento **falló** sin respuesta del firmware.
- **`the third-party framework-opera-20261203-05`** → **CITAR.** Segunda captura de tráfico PLB1 (companion 0.1.20), más rica (mitm 160 MB, 42,569 dumps). Confirma y extiende el PLB1 (`bundle.upload.adopt`, `desktop.plugin.enable`, `sealed.*`). `device.adb` = 0. No contradice nada.
- **`session-20261129-220641`** → **DESCARTABLE** (vacía: todos los `.jsonl` a 0 bytes).
- **`session-20261129-220813` / `session-20261130-004832` / `selftest-verify`** → **DESCARTABLES.** Auto-tests del harness Frida contra procesos Windows (notepad/charmap/cmd); no tocan las gafas; sin claves ni DUML. Único valor: confirman que el hook de `libusb0.dll` quedó verificado. Los 4 dumps "synthetic" son el patrón `00 11 22 ... ff` (no un frame DUML).

---

## 5. Veredicto

| Afirmación verificada | Estado |
|---|---|
| Hallazgo central: "0x64 ACK-eado pero no abre ADB" | ❌ **Corregido** (0x64 SÍ abre ADB, transitorio ~1 s) |
| DJI-install: endpoints, export vs flash, LOGH/DUSS/SN | ✅ Confirmado byte a byte |
| DJI-install: endpoint IN `ep132`/`EP 0x84` | ❌ **Corregido** → `ep133`/`EP 0x85` |
| PLB1 `0x3f/0x7f` JSON-RPC sobre DUML | ✅ Confirmado en tráfico |
| `device.adb.*` sin auth / 37 métodos públicos | 🟡 **Reetiquetado** estático (0 en tráfico) |
| the third-party framework deshabilita `adbd` / `/dev/.the third-party framework_adb_authorized` | 🟡 Estático; en tráfico solo ausencia de ADB (ya correcto) |
| Frontend JS (adb-enabled, device-jobs, core-removal) | ✅ Estático, correcto |

**Conclusión:** la investigación está bien encaminada; el núcleo es correcto y está bien respaldado. La verificación valió la pena: corrigió el hallazgo central (que cambia la estrategia ADB) y un error de endpoint, y ajustó la frontera entre lo *observado en captura* y lo *inferido del binario*.

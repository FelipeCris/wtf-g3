# LOGH `.enc` — Cifrado Verificado, Proveniencia y Cruce con Unidad A

> **Contexto:** Tarea posterior al mapeo del motor AES de `DJILog.dll` (§9 de [`I1_USB_EXPORT_EXTRACT.md`](I1_USB_EXPORT_EXTRACT.md)).
> **Regla de certeza:** `✅ Confirmado` (evidencia en disco/ruta), `🟡 Hipótesis/Parcial`, `❌ Descartado`.

---

## 0. Corrección 2026-12-04 — El cifrado LOGH de los `.enc` ocurre en las GAFAS, no en el PC

> Esta sección prevalece sobre §1–§3 donde contradigan. Hallazgo por análisis de cadenas
> y cabeceras (sin decompilar todavía).

**Razonamiento:** los `.enc` de `install1_enc_samples/` se reensamblaron desde `EP 0x85 IN`
(gafas → PC) del `usb-bus.pcap` (`I1_USB_EXPORT_EXTRACT.md` §3–5). Si viajan ya cifrados por
el cable, se cifraron antes de salir de las gafas. Por tanto el `Rijndael` de `DJILog.dll`
(PC) **no es** quien produjo estos archivos.

**Evidencia en el firmware (baseline `20261124`):**

| Archivo | SHA-256 | Evidencia |
|---|---|---|
| `snapshots/baseline-20261124/files/system/lib64/liblog_util.so` | `e89e95c5…664cd8` | ✅ Contiene `LOGH` y `log_init_encrypt_ctx`, `log_encrypt_fragment`, `log_set_encrypt_param`, `aes_cbc_encrypt`, `aes_ctr`, `encrypt_by_pub_key`, `amt_get_derive_log_key`, `amt_get_randombuffer`; mensajes `fail to get random number` → `fail to derive log key`; `file header version %d illegal`; `/tmp/skip_encrypt_state_check`. |
| `snapshots/baseline-20261124/files/system/bin/dji_ftpd` | `2f4dc443…6a5400d` | ✅ Contiene `LOGH`, `amt_get_derive_log_key`, `dji_log_header_init`, `/blackbox/export_tmp/{info,hms}`, `do not encrypt: %s`. |
| `snapshots/baseline-20261124/files/system/lib64/libamt_util.so` | `034268d6…19467e` | ✅ `amt_get_derive_log_key` / `amt_get_randombuffer` implementados vía **TEE** (`libteec.so`, `TEEC_InvokeCommand`, `keyrepo_*`). |
| `snapshots/baseline-20261124/files/system/etc/logutil_rsa.pub` + `logutil_pubkey_label_id.cfg` | `a43146fc…9bbb8b` | ✅ Clave pública RSA-2048 con label `f98f8f8c-c5d54fee-0779c065-675f24fd` (otro tipo de cifrado de log, `encrypt_by_pub_key`). |
| `REA-QWEN/work/install1_enc_samples/*.enc` | — | ✅ Cabecera LOGH: `0x48` = tipo `7`; `0x4c` = 16 B aleatorios **distintos por archivo** (`index.enc`: `8b33ffa3…71ff`; `iq_log_v1_6`: `1f578d2b…180a`); **no hay bloque RSA de 256 B** en los 160 B de cabecera. |

**Interpretación (🟡 hipótesis fuerte, pendiente de decompilar `liblog_util.so`):**
el tipo `7` usa una clave AES derivada **dentro del TEE de las gafas** (`amt_get_derive_log_key`)
a partir de los 16 B aleatorios de la cabecera (`0x4c`) y posiblemente del identificador del
dispositivo/clave (`0x28` = `‹key-id-redactado›`). El esquema RSA (`logutil_rsa.pub`) parece otro *(valor redactado por política de privacidad; obtén el tuyo con `secrets/keyvault.py` / extracción en `secrets/README.md`)*
tipo de cifrado no usado en estas muestras.

**Consecuencias:**
1. **❌ (probable)** El hook Frida sobre `DJILog.dll` (`FUN_10014390`) en el PC **no** obtendrá la
   clave de estos `.enc`. Puede seguir siendo útil para los logs propios de DJI Assistant, pero
   deja de ser prioritario.
2. **🟡 Vía alternativa con root en las gafas:** llamar a `amt_get_derive_log_key` (vía
   `libamt_util.so`) con los 16 B de `0x4c` para obtener la clave de cada archivo. Requiere
   decompilar la firma real primero (Ghidra sobre `liblog_util.so` / `libamt_util.so`).
3. **🟡** `dji_ftpd` (`do not encrypt: %s`) y `liblog_util.so` (`/tmp/skip_encrypt_state_check`)
   sugieren rutas de exportación sin cifrar; no verificado.
4. El valor práctico es bajo: casi todos los `.enc` tienen copia legible en la baseline (§4); solo
   falta el vuelo `S2Whole-0363`.

**Siguiente paso en disco (0 riesgo):** decompilar `log_init_encrypt_ctx`, `log_encrypt_fragment`
y `amt_get_derive_log_key` con `scripts/Invoke-GhidraHeadless.cmd` + `DecompileFunctions.java`.

---

## 1. Cifrado — Qué quedó verificado (✅)

> **Nota 2026-12-04:** esta sección describe el motor AES de `DJILog.dll` **del PC**. Según §0,
> no es el que cifró las muestras `.enc` exportadas desde las gafas.

El contenedor `LOGH` (header 160 B, magic `LOGH`, version 2) usa un motor **AES-256-CBC** con **PKCS#7**, implementado estáticamente en `DJILog.dll` (no depende de OpenSSL para esto).

| Elemento | Evidencia |
|---|---|
| **Algoritmo** | AES-256 (clave 32 B, bloque 16 B) — `FUN_10014390` valida `0x10/0x18/0x20` y calcula 10/12/14 rondas (`djilog_aes1.txt`). |
| **Modo** | **CBC** — estado de encadenamiento en objeto `Rijndael` offset `+0x3f4`, actualizado con `memcpy` cada bloque (`FUN_10012f60`/`FUN_10013e00`, `djilog_encrypt.txt`). |
| **Padding** | PKCS#7 — `memset(_Dst, 0x10 - remainder, ...)` en los 4 llamadores (`djilog_thunkcallers.txt`). |
| **Init** | `FUN_10014390`: `param_1`=clave (32 B), `param_2`=IV (16 B) → copiado a `+0x3d4` y `+0x3f4`. |
| **Bloque** | `FUN_10013150` (encrypt) / `FUN_10013ff0` (decrypt) / `FUN_100148c0` (XOR feedback). |
| **4 rutas** | `FUN_100111c0`/`1380`/`1720`/`1900` — 2 con clave global `DAT_1002d244`, 2 con clave derivada de `QString`. |
| **API** | `DirectWriteEx`→`WriteLogToFile`→`FUN_10003ed0` (mutex `DAT_100462b0`). `ConstData` = gestión de buffers (no clave). |

**Corrección del supuesto previo:** NO es AES-128-CBC con clave fija (`0x28`/`0x4c`). Es **AES-256-CBC** con clave/IV de **runtime**.

---

## 2. Cifrado — Qué queda pendiente para descifrar `.enc` (🟡)

Los valores reales de clave (32 B) y IV (16 B) **no están en la imagen estática**:
- `DAT_1002d244` (`file 0x2b244`) es un struct vacío en el binario (`ref=alloc=size=0` en `0x10025e00`); se puebla en runtime.
- La ruta dinámica (`FUN_100111c0`/`1720`) deriva la clave de una `QString`.
- Las funciones de write/serialize (`FUN_10003ed0`→`FUN_100078d0`) solo construyen una lista enlazada; el cifrado ocurre al flush/serialización, llamando a las 4 rutas crypto.

**Firma exacta de `Rijndael::init` (`FUN_10014390`, RVA `0x14390`, ImageBase `0x10000000`)** — `djilog_aes1.txt`:
```c
void __stdcall FUN_10014390(uint *key, void *iv, int keylen, size_t ivlen);
// thiscall real: ECX = objeto Rijndael (this)
```
- `key` (`param_1`): bytes de la clave, leídos para expandir la tabla (`0x414`...).
- `iv` (`param_2`): copiado a `this+0x3d4` y `this+0x3f4` (`memcpy` de `ivlen` bytes).
- `keylen` (`param_3`): `0x20`=32 (AES-256), `0x18`=24, `0x10`=16.
- `ivlen` (`param_4`): `0x10`=16 (bloque/CBC).

Para AES-256-CBC se espera `keylen==0x20` y `ivlen==0x10`.

**Instrumentación construida (esta sesión):**
| Archivo | Función |
|---|---|
| `REA-QWEN/scripts/frida_hook_logh_key.js` | Hook de `FUN_10014390` (RVA `0x14390`) + las 4 rutas crypto; captura `key`(32 B)/`iv`(16 B). |
| `REA-QWEN/scripts/logh_capture_key.py` | Runner `frida-py`: spawn/attach a `DJIService_consumer.exe`, recolecta JSONL. |
| `REA-QWEN/scripts/logh_decrypt.py` | Descifrador LOGH (header 160 B + AES-256-CBC + PKCS#7). Verificado con payload dummy. |

**Flujo de descifrado (una vez capturada la clave/IV real):**
```bash
python REA-QWEN/scripts/logh_capture_key.py --spawn <ruta>\DJIService_consumer.exe -o captures/logh_key_captured.jsonl
# ... provocar exportación de logs para disparar el cifrado ...
python REA-QWEN/scripts/logh_decrypt.py REA-QWEN/work/install1_enc_samples/index.enc \
  -k <hex32> -i <hex16> -o index.dec --show
```

**Pendiente (bloqueante):** Ejecutar el hook contra una instancia real de `DJIService` que escriba `.enc` y capturar `key`/`iv`. Las claves del protocolo WS (`ENC_KEY`/`DEC_KEY`) **no** aplican a LOGH (verificado: `try_dec.py` → salida basura).

**Hallazgos del ejecutable (`DJIService_consumer.exe`, 17 MB):**
- **Import único de `DJILog.dll`:** `DJILogUiService::Ptr()` (singleton getter). El cifrado se dispara vía métodos virtuales del singleton (`DirectWriteEx`/`WriteLogToFile`/etc.), no por imports directos de crypto.
- **Spawn standalone falla:** `frida.spawn` → el proceso termina al instante ("connection is closed"); requiere contexto real (gafas/USB/app consumidor).
- **Sin clave hardcoded visible:** escaneo de strings no revela constantes de 32 B (hex/ASCII) ni strings de configuración `key`/`secret`/`aes` en `.rdata`. La clave es derivada/pasada en runtime.
- **Otros imports relevantes:** `LIBEAY32.dll` (OpenSSL, usado para TLS/WS, no para LOGH), `DJIDevice.dll`, `libusb0_dji.dll`.

---

## 3. Proveniencia de los `.enc` en `install1_enc_samples/` (✅ / 🟡)

**Ubicación:** `REA-QWEN/work/install1_enc_samples/` (12 archivos `.enc` + `list.json` legible).

| Dato | Valor | Fuente |
|---|---|---|
| **Unidad** | **A** (`e3t_zv902` / `ZV902`) | `logh_analysis.json` (`device_bytes=6533745f7a763930` = `e3t_zv90`) + `export_list.json` (`sn=‹sn-redactado›`, `type=ZV902`). |
| **Sesión** | **`install1`** — exportación de logs (gafas → PC). | `I1_USB_EXPORT_EXTRACT.md` §5: `install1` = 683 MB en `EP 0x85` IN, 204 archivos; `install2`/`3` = flash (PC → gafas). |
| **Canal** | USB oficial DJI (`DJIService.exe` / WS `:19870`), framing DUML `0x00/0x2a`, bloques 980 B. | `I1_USB_EXPORT_EXTRACT.md` §3. |
| **Origen de datos** | **Gafas** (`/blackbox/` de la Unidad A). | Los archivos son logs blackbox (`iq_log`, `S2Whole`, `dfall`, `ET_*`, etc.). |
| **Lugar del cifrado LOGH** | **Gafas** (`liblog_util.so` / `dji_ftpd` + TEE vía `libamt_util.so`) — corregido 2026-12-04, ver §0. | Los archivos ya llegan cifrados en el stream DUML `EP 0x85 IN`; el cifrado es previo a la transferencia USB. |

> **Resumen de origen (corregido):** Los datos **salen de las gafas** (Unidad A) y **ya salen cifrados**: el empaquetado LOGH/AES lo hace el firmware de las gafas al exportar. La afirmación anterior ("cifrado en el PC vía `DJIService.exe`") era incompatible con haber extraído los `.enc` del tráfico USB gafas → PC.

---

## 4. Cruce con el inventario de recuperación de Unidad A (✅ / 🟡)

Fuente del inventario: [`RECOVERY_INVENTORY.md`](RECOVERY_INVENTORY.md) + `snapshots/baseline-20261124/` (FW `10.00.67.17`, 2026-11-25) + `My Backup/`.

| `.enc` (cifrado) | Tamaño | ¿Copia legible ya existe? | Ruta de copia legible | Veredicto |
|---|---:|---|---|---|
| `iq_log_v1.dat.enc` / `_1` / `_6` | 544 B | **✅ Sí** | `baseline/files/blackbox/camera/log/iq_log_v1_0..9.dat` (361 B c/u) + `My Backup` | Redundante — ya legible |
| `dfall00.log.enc` | 10 MB | **✅ Sí** | `baseline/files/blackbox/system/dfall00.log` (5 MB) / `dfall01.log` (10.5 MB) + `My Backup` | Ya legible (tamaños difieren por sesión/rotación) |
| `upgrade_report_tmp.enc` | 592 B | **✅ Sí** | `baseline/files/blackbox/system/upgrade_report_tmp` (5.6 KB) + `My Backup` (5.2 KB) | Ya legible |
| `poweron_count.enc` | 192 B | **✅ Sí** | `baseline/files/blackbox/info/poweron_count` (4 B) + `event_track/poweron_times.txt` | Ya legible |
| `ET_e3t_zv902_latest_index.enc` | 192 B | **✅ Sí** | `baseline/files/blackbox/system/event_track/ET_e3t_zv902_latest_index` (2 B) | Ya legible (pointer/index) |
| `list.json.enc` | 1104 B | **✅ Sí** | `install_extracted_files/list.json` (29,775 B) legible | Ya legible (versión grande extraída del USB) |
| `export_list.json.enc` | 73,888 B | **✅ Sí** | `install_extracted_files/export_list.json` (73,973 B) legible | Ya legible |
| `S2Whole-0363-01.log.enc` | 61 MB | **🟡 Parcial** | Familia `S2Whole-0482..0500-*.log` en baseline/My Backup; **vuelo 0363 no presente** | Familia cubierta; esta instancia específica ausente |
| `index.enc` | 192 B | **🟡 Por confirmar** | `boot_index`/`tombstones/index`/`emmc_index` existen como pointers (2 B), no el contenido de 32 B | Contenido no verificado contra copia legible |

### Conclusión del cruce

- **La exportación LOGH es en su mayoría redundante** respecto a la baseline `20261124` y `My Backup`. Casi todos los archivos cifrados tienen una **copia legible equivalente** en el respaldo.
- **No hay brecha de recuperación crítica** por estos `.enc`: los datos del blackbox (IQ logs, dfall, upgrade_report, event_track, poweron, list/export) ya están disponibles en claro.
- **Única brecha parcial:** el vuelo **`S2Whole-0363`** específico (los demás vuelos 0482–0500 sí están en baseline/My Backup). El `.enc` de 61 MB podría contener datos de ese vuelo que no están en la baseline, pero **no se puede verificar sin descifrar** (sección 2).
- **`index.enc` (192 B)** y el contenido específico de `ET_..._latest_index` están "por confirmar" respecto a una copia legible idéntica.

---

## 5. Evidencia local

- **Análisis LOGH:** `REA-QWEN/work/install1_enc_samples/logh_analysis.json`, `enc_summary.json`.
- **Listas legibles:** `REA-QWEN/work/install_extracted_files/` (`export_list.json`, `list.json`, `boot_list.json`, `log_list.json`).
- **Motor AES:** `REA-QWEN/work/djilog_aes1.txt`, `djilog_encrypt.txt`, `djilog_thunkcallers.txt`, `djilog_api3.txt`, `extract_key.py`, `extract_iv.py`, `resolve_thunks.py`.
- **Firma `Rijndael::init` / API / write-path:** `REA-QWEN/work/djilog_ctor_constdata.txt` (constructor/`ConstData`/`DirectWriteEx`/`WriteLogToFile`), `djilog_8360_9fc0.txt` (buffer mgmt), `djilog_3ed0.txt`, `djilog_78d0.txt` (lista enlazada).
- **Instrumentación / descifrado:** `REA-QWEN/scripts/frida_hook_logh_key.js`, `logh_capture_key.py`, `logh_decrypt.py` (verificados; pendientes de clave/IV real).
- **Proveniencia USB:** `captures/dji-originalfirm-install/usb-bus.pcap` (660 MB) → `I1_USB_EXPORT_EXTRACT.md` §3–5.
- **Inventario:** `snapshots/baseline-20261124/manifest.json`, `VERIFICATION-D4.md`, `My Backup/manifest.json`.

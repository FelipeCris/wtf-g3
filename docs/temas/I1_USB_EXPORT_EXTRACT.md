# P1.3 — Extracción USB de `dji-originalfirm-install` (I1): `EP 0x81` + `export_list.json`

> **Fuente:** `captures/dji-originalfirm-install/usb-bus.pcap` (660.2 MB, 187,461 paquetes, linktype 249).
> **Scripts:** `REA-QWEN/work/scan_install_eps.py`, `extract_ep81.py`, `analyze_ep81.py`, `scan_ep85_announce.py`, `extract_export_list.py`.
> **Salida:** `REA-QWEN/work/install_extracted_files/` (`export_list.json`, `list.json`, `boot_list.json`, `log_list.json`) + `install_ep81/` (`ep81_in_stream.bin`).

---

## 1. Encuesta de endpoints (`EP`) en `dji-originalfirm-install` ✅

| `EP` | Paquetes | Bytes | Natureza |
|------|---------:|------:|----------|
| `0x00` | 796 | 4,612 | Control (setup/status). |
| `0x01` | 740 | 59,072 | Control/notify. |
| `0x02` | 3,010 | 55,466 | Bulk/control. |
| `0x04` | 4,614 | 65,170 | **DUML OUT** (host→gafas). |
| `0x80` | 286 | 4,042 | Control IN. |
| **`0x81`** | **121,878** | **504,384** | **Interrupt IN** (telemetría/log). |
| `0x82` | 238 | 952 | Interrupt. |
| `0x83` | 1,852 | 13,580 | Interrupt. |
| **`0x85`** | **54,047** | **683,504,491** | **Bulk IN** (exportación de logs/firmware). |

Dispositivos detectados incluyen `vid=0x2ca3 pid=0x0020` (`1:43`) = **DJI Goggles 3**.

---

## 2. `EP 0x81 IN` — stream binario de telemetría (no JSON) ✅

- **Tamaño:** 504,384 B en 60,397 paquetes IN (0 paquetes OUT).
- **Contenido:** **100 % binario**, sin strings legibles (`strings >= 8 chars` = 0).
- **Estructura observada:** registros repetidos de 8 B con valores `0x01`, `0xff`, `0xfe`, `0xfc` y ceros. Ejemplo (`ep81_in_stream.bin[:32]`):
  ```
  00 00 00 00 01 00 ff ff 00 00 00 00 00 00 fe ff 00 00 ...
  ```
- **Conclusión:** `EP 0x81` es un canal de **interrupción/telemetría** (probablemente estado/log en vivo durante la instalación), **no** el transporte de archivos. El `export_list.json` **no** está aquí.
- **Evidencia:** `REA-QWEN/work/install_ep81/ep81_in_stream.bin` (504,384 B).

---

## 3. `EP 0x85 IN` — transporte DUML `0x00/0x2a` de archivos (683 MB) ✅

El stream `EP 0x85 IN` usa frames DUML v1 (`0x55` + CRC8/CRC16) con `cmd 0x00/0x2a`. El payload codifica el tipo:
- `payload[0] == 1`: **anuncio** (`size` u32 LE + `nlen` u8 + `name`).
- `payload[0] == 3`: **digest** (MD5 16 B).
- `payload[0] == 4`: **bloque de datos** (`index` u32 LE + bloque de **980 B**).

### 3.1 Inventario de archivos anunciados (204 únicos)

El escaneo de `scan_ep85_announce.py` encontró **210 anuncios** (204 nombres únicos). Incluye:
- `export_list.json` (3 instancias: 73,973 / 73,710 / 73,446 B).
- `export_list.json.enc` (73,888 B).
- `list.json` (29,775 / 4,232 / 921 B), `boot_list.json.enc`, `log_list.json.enc`.
- `iq_log_v1_6.dat.enc` (544 B) y `iq_log_v1_*.dat.enc` (serie 0–9).
- `system.log{,1-5}.enc` (~33.5 MB cada uno), `cam.log{,1-3}.enc` (~50 MB), `lvmonitor_*.bin.enc` (múltiples), `hms_*.log.enc`, `ET_e3t_zv902_*.json.gz.enc`, `df*.log.enc`, `kmsg.log.*.enc`, `upgrade.log.*.enc`, `tombstone*.enc`, `console-ramoops-*.enc`, `af_ch*.dat.enc`, `imu_vsync*.dat.enc`, etc.

### 3.2 `export_list.json` — reensamble completo ✅

Extraído con **0 bloques faltantes** (76 bloques de 980 B = 73,973 B, igual al tamaño anunciado).

**Contenido (JSON válido):**
```json
{
  "product_info": { "sn": "‹sn-redactado›", "type": "ZV902", "drone_type": 0 }, *(valor redactado por política de privacidad; obtén el tuyo con `secrets/keyvault.py` / extracción en `secrets/README.md`)*
  "log_list": [ ... 168 elementos ... ],
  "boot_list": [ ... 100 elementos ... ],
  "addr_list": [ { "addr": "G-E3T", "host_type": 29, "host_index": 2 } ]
}
```

- **`product_info`:** SN `‹sn-redactado›`, modelo `ZV902`.
- **`log_list` (168):** entradas con `id`, `path` (p. ej. `/blackbox/flight0347/dji_dsp/dsp-0347-01.log`), `type`, `module`, `boot_index`, `trigger_index`, `addr`, `size`, `mtime`.
- **`boot_list` (100):** `boot_index`, `start_boot_time_s`, `ctime_s` (`2025-12-27 16:55:44`), `poweron_count`, etc.
- **`addr_list` (1):** `addr=G-E3T`, `host_type=29`, `host_index=2`.

**Archivos extraídos (0 bloques faltantes):**

| Archivo | Bloques | Bytes | Nota |
|---------|--------:|------:|------|
| `export_list.json` | 76 | 73,973 | Manifiesto completo. |
| `list.json` | 31 | 29,775 | Lista de archivos. |
| `boot_list.json.enc` | 34 | 32,592 | Boot logs (`.enc`). |
| `log_list.json.enc` | 29 | 28,304 | Log list (`.enc`). |

---

## 4. Impacto para las preguntas del proyecto

- **Inventario de recuperación (Q1):** `export_list.json` documenta **exactamente qué archivos existen en `/blackbox/`** de la Unidad A (168 logs + 100 boots + addr `G-E3T`). Esto completa el inventario de recuperación con la lista real de exportación.
- **Evidencia de exportación oficial:** Confirma que el canal oficial de DJI (`DJIService.exe` / WS `:19870`) exporta logs vía DUML `0x00/0x2a` sobre `EP 0x85`, con bloques de 980 B y manifest `export_list.json`.

---

## 5. Comparación `install1` / `install2` / `install3` ✅

Se escanearon los tres `usb-bus.pcap` con `REA-QWEN/scripts/usb_capture_compare.py`. La distribución por `EP` revela que **son operaciones distintas**:

| Capture | pcap | `EP 0x04` OUT | `EP 0x85` IN | `EP 0x81` IN | Archivos anunciados |
|---------|-----:|--------------:|-------------:|-------------:|---------------------|
| **`install1`** | 660 MB | 65 KB | **683 MB** | 504 KB | **204** |
| **`install2`** | 1.49 GB | **1.41 GB** | 922 KB | 4.24 MB | 1 |
| **`install3`** | 311 MB | **293 MB** | 179 KB | 1.02 MB | 0 |

**Interpretación:**
- **`install1` = exportación de logs** (gafas → PC): toda la data está en `EP 0x85` IN (683 MB) con 204 archivos blackbox.
- **`install2` / `install3` = instalación/flash de firmware** (PC → gafas): la data está en `EP 0x04` OUT (1.41 GB y 293 MB). `EP 0x85` solo lleva ACKs/estatus y un `export_list.json` residual.

**`export_list.json` extraído también en `install2`** (75 bloques, 73,167 B, 0 faltantes):
- Mismo SN `‹sn-redactado›`, tipo `ZV902`.
- `log_list`: 165 (vs 168 en `install1`); `boot_list`: 100.

**`install3`:** 0 anuncios en `EP 0x85` (confirmado como sesión de flash puro, sin exportación de logs).

---

## 6. Formato de contenedor `LOGH` (archivos `.enc`) ✅

Todos los archivos `.enc` de `install1` usan un contenedor binario con magic **`LOGH`** y header de **160 B** (`0xa0`). El payload (`total − 160`) es cifrado. (Supuesto inicial AES-128-CBC **superado**: ver §9 y, sobre dónde se cifra, [`LOGH_ENC_PROVENIENCE_AND_INVENTORY.md`](LOGH_ENC_PROVENIENCE_AND_INVENTORY.md) §0 — el cifrado ocurre en las gafas, `liblog_util.so` + TEE.)

**Estructura del header (160 B):**
```
0x00: "LOGH"            (magic, 4B)
0x04: 0x02              (version, u32)
0x08: 0xa0 = 160        (header_size, u32)
0x0c: 0x00
0x10: payload_size      (u32 LE; confirmado = total - 160 para todos los archivos)
0x18: "e3t_zv902"       (device_id, 9B + null)
0x21: 0x0a              (campo desconocido / count)
0x28: "‹key-id-redactado›"  (16B ASCII — probable key-ID / licencia, distinto del SN ‹sn-redactado›)
0x48: 0x07              (u32 — posible tipo de algoritmo/clave)
0x4c: <16 bytes bin>    (1f 57 8d 2b 7e 22 ae fe 54 c2 e4 d4 92 a7 18 0a — posible clave/IV AES-128)
0x60..0x9f: ceros
```

**Evidencia:** Extraídos y verificados (`REA-QWEN/work/install1_enc_samples/`):
- `iq_log_v1_6.dat.enc` (544 B, payload 384 B).
- `S2Whole-0363-01.log.enc` (61.3 MB, payload 61,296,672 B).
- `dfall00.log.enc`, `list.json.enc`, `index.enc`, `upgrade_report_tmp.enc`, etc.

El campo `0x28` (`‹key-id-redactado›`, 14 chars + 2 null) y el bloque binario `0x4c` (`‹clave-iv-candidato-redactado›`) son los candidatos a clave/IV.

**Prueba de descifrado (❌):** Se probaron AES-128-CBC con:
- Clave `0x28` / `0x4c` × IV (primeros 16 B del payload / ceros).
- Resultado: ninguna combinación produce texto legible (ratio legible 0.28–0.41). La derivación real de la clave/IV es **desconocida** — probablemente involucra el key-id (`‹key-id-redactado›`) o una clave derivada en `DJIService.exe` / firmware. Esto vincula el descifrado con **P1.2** (RE del servicio).

> **Actualización §9 (✅):** La implementación real de cifrado está en **`DJILog.dll`** (`Rijndael` enlazado estáticamente), no en `DJIService.exe`. Se confirmó que es **AES-256** (clave 32 B, bloque 16 B) con **padding PKCS#7**, no AES-128-CBC con clave fija. Las claves se cargan en **runtime** (global `DAT_1002d244` vacío en la imagen estática + derivación desde `QString`). Ver sección 9.

---

## 7. Pendiente / siguiente paso

- **P1.3 restante:** Analizar el contenido de los `.enc` grandes de `install1` (683 MB) — verificar si son AES-128-CBC (`IQLOG`) sin claves; comparar los `EP 0x04` de `install2/3` contra los firmware `IM*H` conocidos.
- **P1.2 (parcial):** RE de `fs_usb.dll` ✅ — ver sección 8. Queda: `DJIService.exe` (origen `auth_key` CDN, `<md5>.cache`) y `libusb0_dji.dll` (framing `BULK-v1`/`v2` real).
- **Ghidra:** El fallo de los scripts experimentales quedó resuelto para el
  flujo de decompilación por nombre en `79395be`. Se verificó una función de
  `libduml_payload.so` con el [post-script del repositorio](GHIDRA_HARNESSES.md#decompilación-desde-un-post-script).

---

## 8. RE de `fs_usb.dll` — Arquitectura de drivers USB (P1.2) ✅

`fs_usb.dll` (158,7 KB, Consumer series `DJIEngine`) es una **fachada de selección de driver**. Los exports `fs_usb_read`/`fs_usb_write`/`fs_usb_open` son wrappers de **dispatch virtual** (vtable). `fs_usb_create_driver(type, ...)` instancia una de 3 clases según `type`:

| `type` | Constructor | Vtable class | DLL cargada (`LoadLibraryA`) | Nombre interno |
|---|---|---|---|---|
| **0** | `FUN_10003260` | `libusb0_wrapper` | `libusb0.dll` (85,2 KB) | `"libusb0"` |
| **1** | `FUN_10004720` | `libusb0_dji_wrapper` | `libusb0_dji.dll` (81,9 KB) | `"libusb0_dji"` |
| **2** | `FUN_10007750` | `win_vcom_wrapper` | (VCOM Windows) | `"WIN-VCOM"` |

**Dispatch:** `fs_usb_read` llama `*(this + 0x14)` (vtable idx 4); `fs_usb_write` llama `*(this + 0x18)` (vtable idx 5).

**Conclusión:** `fs_usb.dll` no contiene el framing `BULK-v1`/`BULK-v2` ni la cifra; solo selecciona el backend. La lógica real de transferencia bulk y el framing DUML `0x00/0x2a` están en **`libusb0_dji.dll`** (el wrapper de DJI). El `LOGH`/AES y el `auth_key` CDN están en `DJIService.exe`.

**`libusb0_dji.dll` (81,9 KB) — capa raw:** `usb_bulk_read`/`usb_bulk_write` (exports) son wrappers finos que delegan a `FUN_10004f79` (implementación de transferencia). `usb_bulk_setup_async` crea una estructura de 0x3c B con evento de espera. **No hay** framing `BULK-v1`/`v2` ni cifrado aquí → el framing DUML se aplica en la clase `libusb0_dji_wrapper` de `fs_usb.dll` (tipo 1) o en `DJIService.exe`.

**Evidencia:** `REA-QWEN/work/fsusb_ctor.txt` (constructores), `REA-QWEN/work/fsusb_dump.txt` (exports), `REA-QWEN/work/ldji_bulk.txt` (bulk raw).

### 8.1 Mapeo de vtables por clase + read/write crudo (P1.2) ✅

`fs_usb.dll` es **x86 (32 bits)** → entradas de vtable de **4 bytes** (`getInt`). Con Ghidra (`scripts/ghidra/G3DumpVtables.java`), mapeo las vtables concretas y resuelvo cada puntero a función:

| Clase | Vtable addr | Entradas relevantes (índice → función) |
|---|---|---|
| **Base/interface** | `@ 1001f25c` | `[1]-[6]` = `purecall`; `[7]-[9]` shared `FUN_100023f0/22f0/2370`; `[10]` `guard_check_icall` |
| **`libusb0_wrapper`** (0) | `@ 1001f2a8` | `FUN_100036f0`, `FUN_10004170`, `FUN_10003c50`, `FUN_100039a0`, `FUN_10003ab0`, `FUN_10004070`, `FUN_100045b0` (strings `libusb0.dll`) |
| **`libusb0_dji_wrapper`** (1) | `@ 1001f668` | `FUN_10004a70`, `FUN_100051b0`, `FUN_10004d50`, `FUN_10004aa0`, `FUN_10004bb0`, `FUN_100050b0`, `FUN_100055d0` (strings `libusb0_dji.dll`) |
| **`win_vcom_wrapper`** (2) | `@ 1001f920` | `FUN_10008610`, `FUN_1000eac0`... (VCOM/serial) |

**`libusb0_dji_wrapper` — read/write = passthrough crudo (sin crypto/framing):**

- **read** `FUN_100050b0` (`REA-QWEN/work/fsusb_dji_methods.txt:220`):
  `iVar1 = (*DAT_10025560)(this+0x9c, ep_in(0x6e), buf, size, 500, ...)` — llamada directa al thunk IAT `DAT_10025560` (`usb_bulk_read` en `libusb0_dji.dll`), timeout 500 ms. El buffer se entrega sin transformación.
- **write** `FUN_100055d0` (`:460`):
  `iVar1 = (*DAT_10025564)(this+0x9c, ep_out(0x70), buf, size, 1000, ...)` — thunk `DAT_10025564` (`usb_bulk_write`), timeout 1000 ms.
- **open** `FUN_10004d50` (`:101`): abre device (`DAT_10025554`), selecciona interfaz (`DAT_1002556c`), y fija el modo **"BULK-v2"** (`FUN_10003650(...,"BULK-v2")`, `:149`). Luego loguea `bulk: vid=... pid=... inf=... ep_in=... ep_out=...`.

**Interpretación:** "BULK-v1"/"BULK-v2" es un **identificador de modo** configurado en apertura, no un esquema de framing de bytes aplicado al buffer. El wrapper DJI (tipo 1) delega íntegramente a `libusb0_dji.dll`. Por tanto:

- **Flujo de datos confirmado:** `fs_usb_read/write` → vtable[4/5] → `FUN_100050b0/55d0` → `DAT_10025560/64` → `FUN_10004f79` (`libusb0_dji.dll`, USB crudo).
- **El framing DUML (`DEV`/`CHN`/`DAT`) y el cifrado NO están en `fs_usb.dll` ni en `libusb0_dji.dll`.** Deben aplicarse en la capa DUML (`libduml_payload.so`) o en `DJIService.exe`.

**Evidencia 8.1:** `REA-QWEN/work/fsusb_vtables32.txt` (vtables 32 bits), `REA-QWEN/work/fsusb_dji_methods.txt` (métodos DJI), `REA-QWEN/work/check_arch.py` (confirmación x86). Scripts nuevos: `scripts/ghidra/G3DumpVtables.java` (dump vtable 32b defensivo), `scripts/ghidra/G3DumpClassVtables.java` (búsqueda por nombre de clase).

### 8.2 Comparación `libusb0_wrapper` (v1) vs `libusb0_dji_wrapper` (v2) ✅

El wrapper estándar (`@ 1001f2a8`) es estructuralmente idéntico al DJI; solo cambia el backend DLL y la string de modo. **"BULK-v1" / "BULK-v2" es el identificador del driver bulk, no un esquema de framing de bytes** sobre el payload DUML.

| Operación | `libusb0_wrapper` (type 0) | `libusb0_dji_wrapper` (type 1) |
|---|---|---|
| Mode string (en open) | **"BULK-v1"** (`FUN_10003c50:149`) | **"BULK-v2"** (`FUN_10004d50:149`) |
| open thunk | `DAT_10025520` | `DAT_10025554` |
| **read** (ep `this+0x6e`, timeout 500ms) | `FUN_10004070` → `DAT_1002552c` | `FUN_100050b0` → `DAT_10025560` |
| **write** (ep `this+0x70`, timeout 1000ms) | `FUN_100045b0` → `DAT_10025530` | `FUN_100055d0` → `DAT_10025564` |
| close thunk | `DAT_10025524` | `DAT_10025558` |
| DLL destino | `libusb0.dll` | `libusb0_dji.dll` |

**Confirmado:** ambos wrappers entregan el buffer al thunk IAT sin cifrado ni framing intermedio. La diferencia es únicamente la implementación de transferencia bulk en la DLL subyacente (`libusb0.dll` estándar vs `libusb0_dji.dll` custom de DJI → `FUN_10004f79`).

**Evidencia 8.2:** `REA-QWEN/work/fsusb_libusb0_methods.txt` (métodos wrapper estándar: `FUN_10003c50` open "BULK-v1", `FUN_10004070` read, `FUN_100045b0` write).

---

## 9. Motor AES de `DJILog.dll` — cifrado LOGH (P1.2/P1.3) ✅

> **Nota 2026-12-04:** el motor descrito aquí es el del **PC**. Los `.enc` de esta captura llegan ya cifrados por USB desde las gafas, donde el cifrado lo hace `liblog_util.so` con clave derivada en TEE (`libamt_util.so`). Ver [`LOGH_ENC_PROVENIENCE_AND_INVENTORY.md`](LOGH_ENC_PROVENIENCE_AND_INVENTORY.md) §0.

`DJILog.dll` (311,7 KB, x86) contiene la **implementación real de cifrado** de los archivos `.enc`/LOGH. No depende de `libeay32.dll`/OpenSSL para esto: tiene una clase **`Rijndael`** enlazada estáticamente, más una tabla base64 modificada y la clase `DJILogger` que escribe los logs cifrados.

**Evidencia estática (`REA-QWEN/work/dji_assistant/strings_DJILog_dll.txt`):**
- `:727` `.?AVCRijndael@@` — clase AES enlazada.
- `:213-217` strings de error de librería AES: `"Object not Initialized"`, `"Data not multiple of Block Size"`, `"Empty key"`, `"Incorrect key length"`, `"Incorrect block length"`.
- `:85` tabla base64 modificada: `abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890| :` (`|`/`:` en vez de `+`/`/`) — VA `0x10021580`.
- `:263-334` clase `DJILogger` (`WriteLogToFile`, `DirectWrite`, `ConstData`, `SendUiAndLog`).

**Función de expansión de clave — `FUN_10014390` (`@ 10014390`, thunk `@ 10001348`):**
Es `Rijndael::setKey`. Valida que los parámetros sean `0x10`/`0x18`/`0x20` (16/24/32 B = **AES-128/192/256**) y calcula el número de rondas exacto de Rijndael: `10` (128), `0xc`=12 (192), `0xe`=14 (256). Usa S-box `DAT_10021f88` y S-box inversas `DAT_10024188`/`0x24588`/`0x24988`/`0x24d88`.

Layout del objeto Rijndael:
```
+0x04: flag inicializado
+0x3c8: key_size  (16/24/32)
+0x3cc: block_size(16/24/32)
+0x3d0: rounds    (10/12/14)
+0x08..: round keys
```

**4 funciones de cifrado/descifrado que lo invocan (todas AES-256):**

| Función | Clave | Padding | Nota |
|---|---|---|---|
| `FUN_100111c0` | Dinámica (desde `QString::toStdString`) | PKCS#7 (`memset(_Dst, 0x10-remainder, ...)`) | `thunk_FUN_10014390(puVar1, PTR_DAT_1002d244, 0x20, 0x10)` |
| `FUN_10011380` | **Estática global** `DAT_1002d244` (`QByteArray::constData`) | PKCS#7 | idem |
| `FUN_10011720` | Dinámica (`QString`) | PKCS#7 | idem |
| `FUN_10011900` | **Estática global** `DAT_1002d244` | PKCS#7 | idem |

Todas llaman `thunk_FUN_10014390(clave, PTR_DAT_1002d244, 0x20, 0x10)` → **AES-256** (clave 32 B, bloque 16 B).

**Hallazgo crítico sobre la clave:**
- `DAT_1002d244` (`file 0x2b244`) es un objeto `QByteArray` cuya `d` apunta a `0x10025e00` (file `0x24c00`), donde `ref=alloc=size=0` → **QByteArray vacío en la imagen estática**. La clave de 32 B se **puebla en runtime** (no está hardcoded en el binario).
- Por tanto, las 2 rutas "estáticas" dependen de una clave cargada en tiempo de ejecución en `DAT_1002d244`, y las 2 rutas "dinámicas" la derivan de una `QString`.

**Implicación para LOGH:** El descifrado de `.enc` requiere:
1. Identificar **qué `QString`/fuente alimenta** la clave en `FUN_100111c0`/`FUN_10011720`.
2. Identificar **dónde se escribe `DAT_1002d244`** en runtime (fuente de la clave global).
3. Confirmar el **IV** y el modo (CBC vs ECB) — la función `FUN_10014390` es solo la expansión de clave; el cifrado bloque-a-bloque está en las funciones de datos (`FUN_10012f60`, `FUN_10013e00` — llamadas tras `setKey`).

**Evidencia 9:** `REA-QWEN/work/djilog_aes1.txt` (`FUN_10014390` key expansion), `REA-QWEN/work/djilog_thunkcallers.txt` (4 llamadores con AES-256/PKCS7), `REA-QWEN/work/djilog_b64_xref.txt` (`FUN_10010750` encoder base64), `REA-QWEN/work/extract_key.py` (confirmación QByteArray vacío).

**Modo de cifrado — CBC confirmado (`FUN_10012f60` / `FUN_10013e00`):**

Ambas funciones iteran por bloques de `block_size` (`in_ECX + 0x3cc`) y mantienen un **estado de encadenamiento** en `in_ECX + 0x3f4` (el IV / bloque anterior), actualizado con `memcpy` en cada paso → **AES-256-CBC**, no ECB.

- `param_4 == 1` (**encrypt CBC**): `FUN_10013150` (cifra bloque) → `FUN_100148c0` (XOR 16B con estado `0x3f4`) → `memcpy(0x3f4, ...)` (actualiza cadena).
- `param_4 == 2` (**decrypt CBC**): `FUN_10013ff0` (descifra bloque) → `FUN_100148c0` (XOR) → `memcpy(0x3f4, ...)`.
- `else`: loop de bloques sin chain (`FUN_10013150`/`FUN_10013ff0` directos) = ECB / bloque suelto.

**Funciones de bloque identificadas:**
- `FUN_10013150` = AES block **encrypt**
- `FUN_10013ff0` = AES block **decrypt**
- `FUN_100148c0` = **XOR** de 16 B (feedback CBC)
- `in_ECX + 0x3cc` = `block_size` (paso del loop); `in_ECX + 4` = flag inicializado.

**Rol de `param_2` en `FUN_10014390` (`Rijndael::init`) — IV (línea 32-33 de `djilog_aes1.txt`):**
```c
*(in_ECX + 0x3c8) = param_3;              // key_size (0x20=32 → AES-256)
*(in_ECX + 0x3cc) = param_4;              // block_size (0x10=16)
memcpy(in_ECX + 0x3d4, param_2, param_4); // copia 16 B
memcpy(in_ECX + 0x3f4, param_2, block);   // ← IV / estado CBC inicial
```
Por tanto: **`param_1` = clave (32 B)**; **`param_2` = IV (16 B)**. En los 4 llamadores, `param_2` es siempre `PTR_DAT_1002d244`.

**`DAT_1002d244` (struct en imagen estática, file `0x2b244`):**
```
005e0210  bc5d0210  d85d0210  00000000  00000000  00000000  eafbf2b9 31280b21 e4fcc0dc
```
3 punteros a `.rdata` (`0x10025e00`/`0x10025db4`/`0x10025dd8`, cerca de las strings de error AES), 8 B de ceros, y 12 B binarios (`ea fb f2 b9 31 28 0b 21 e4 fc c0 dc`). El `constData` apunta a `0x10025e00` (file `0x24c00`, **todos ceros** = QByteArray vacío). → La clave/IV reales se escriben en **runtime**.

**Resumen del esquema LOGH (✅ confirmado):**
`AES-256-CBC` + **PKCS#7** + clave 32 B (runtime) + IV 16 B (runtime, fuente `DAT_1002d244`/`QString`). Las funciones `FUN_100111c0`/`1380`/`1720`/`1900` preparan el buffer con padding y llaman a `FUN_10012f60`/`FUN_10013e00` con `param_4=1` (encrypt).

**Núcleo de bloque:** `FUN_10013150` (AES block encrypt — S-boxes `DAT_10023988`/`0x23d88`/`0x23588`/`0x23188`, round keys `0x1e8`/`0x208`/`0x414`/`0x434`/`0x454`, rondas de `0x3d0`). `FUN_10007ed0` = destructor/clear de `QString` (NO es setter de IV).

**Evidencia §9:** `REA-QWEN/work/djilog_aes1.txt` (`FUN_10014390` + IV copy), `REA-QWEN/work/djilog_encrypt.txt` (loops CBC), `REA-QWEN/work/djilog_iv_block.txt` (`FUN_10013150` block encrypt + `FUN_10007ed0`), `REA-QWEN/work/extract_iv.py` (struct `DAT_1002d244`).

**Flujo API de escritura (exports resueltos vía thunks `resolve_thunks.py`):**
- `DirectWriteEx` (`FUN_10006e40`) → `DJILogger::WriteLogToFile(&debug_stream, str)`.
- `WriteLogToFile` (`FUN_100076a0`) → lock `_Mtx_lock` (`DAT_100462b0`) → `FUN_10003ed0` (escritura/cifrado real) → `_Cnd_broadcast`.
- `ConstData` (`FUN_100066e0`) **NO es la clave**: construye buffers/path (`basic_iostream`, `QString::toUtf8`, almacena en `DAT_10046310`). Es gestión de datos, no fuente de clave AES.

Por tanto, la clave/IV se inyectan **antes** de estos puntos, probablemente en el ctor/init de `DJILogger` (export ordinal 4: `??0DJILogger@@...` con args `SECTION`, `QString`, `std::string`, `int`, `int`) o en `DJIService_consumer.exe` al llamar la API.

**Pendiente §9 (bloqueante para replicar descifrado):**
1. **Clave 32 B real:** rastrear la escritura runtime en el objeto Rijndael (`param_1` de `FUN_10014390`) — ya sea desde `DAT_1002d244` (ruta estática `FUN_10011380`/`1900`) o desde la `QString` (`FUN_100111c0`/`1720`). El ctor `DJILogger` (ordinal 4) recibe 2 `int` que podrían ser flags de modo/clave.
2. **IV 16 B real:** determinar si `DAT_1002d244` se rellena con un IV fijo o derivado; verificar si coincide con el campo `0x4c` del header LOGH (`1f578d2b7e22aefe...`).
3. **Opción práctica:** instrumentar dinámicamente (`DJIService.exe` / `DJILog.dll`) para capturar `param_1`/`param_2` en la entrada de `FUN_10014390` durante un `.enc` real. Con esos 2 valores se replica AES-256-CBC + PKCS7 y se descifran los `.enc`.

**Evidencia §9 (API):** `REA-QWEN/work/djilog_api3.txt` (`FUN_100066e0`/`10006e40`/`100076a0`), `REA-QWEN/work/resolve_thunks.py` (resolución de thunks export).

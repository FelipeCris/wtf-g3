# Decisión — Pérdida de ADB tras the third-party framework (Unidad A, `session-20261124-04`)

> **Propósito:** Respuesta a Q2 — qué hay evidenciado sobre la pérdida de ADB después de
> instalar the third-party framework. Separa **solicitud PC→ADB / respuesta observada / estado final registrado**
> y mantiene el **watchdog como hipótesis** (`🟡`), no como hecho confirmado.
>
> **Fuentes:** `captures/session-20261124-04/start-admin-layers.ps1`, `frida/logs/usb_libusb.jsonl`
> (30.47 MB), `frida/logs/{net,process,kernel32_usb}.jsonl`, `docs/temas/THIRD-PARTY_ON_DEVICE_Y_RECOVERY.md`.

> **Actualización (verificación 2026-12-04 — ver [`VERIFICACION_CAPTURAS_20261204.md`](VERIFICACION_CAPTURAS_20261204.md)):**
> evidencia de bus nueva desde `captures/adb-the third-party framework-02/` (post-corrección de driver WinUSB): el `cmd_id 0x64`
> stock **SÍ activa ADB** (re-enumeración + interfaz vendor 0xff + handshake `CNXN` con banner `e3t_zv902`),
> pero la interfaz **se derriba en ~1 s**. Esto **refuerza con datos** la hipótesis del watchdog (`🟡`→ más
> probable) y sugiere dos vías: **correr la ventana** (adb inmediato tras 0x64) o **neutralizar el watchdog**.

---

## 0. Veredicto (TL;DR)

**`🟡 Parcial / Hipótesis dominante (no confirmada):`** Tras instalar the third-party framework, la Unidad A
**no se presenta como dispositivo ADB** durante la sesión de captura. El companion
(`the third-party framework-companion.exe`) toma el control del bus USB vía **libusb directo** (bypass de
`adbd`), intenta negociar interfaces (`SET_INTERFACE`), y los reads en `ep133` fallan
repetidamente (`n=-116`). El **watchdog** como causa raíz de la pérdida **no está confirmado**;
se mantiene como hipótesis de trabajo.

---

## 1. Línea Temporal — Solicitud / Respuesta / Estado (session-04)

| Momento | Acción | Evidencia | Interpretación |
|---|---|---|---|
| **T0 — Inicio sesión** | PC **mata ADB** | `start-admin-layers.ps1:6-7`: `adb kill-server` + `Get-Process adb \| Stop-Process -Force` | El PC destruye la sesión ADB previa antes de iniciar la captura the third-party framework |
| **T1 — Companion activo** | `pid=3216` (`the third-party framework-companion.exe`) usa **libusb** | `usb_libusb.jsonl` (30.47 MB, 262,656 líneas) | El companion no usa `adb`; habla USB directo |
| **T2 — Escritos OUT** | `usb_bulk_write ep=4` (13 B, 74 B, 998 B) | Líneas 98, 119, etc. | Comandos DUML/PLB1 hacia el dispositivo |
| **T3 — Reads IN** | `usb_bulk_read_ret ep=133` → **`n=77`** (éxito) y **`n=-116`** (fallo repetido) | Líneas 102 (`n=77`), 104 (`n=44`), 114-137 (`n=-116` en cadena) | El companion espera datos en `ep133`; la mayoría de reads fallan |
| **T4 — Negociación** | `usb_control_msg request=10` (`SET_INTERFACE`, `value=4`/`index=...`), `request=8` (`GET_STATUS`), `request=6` (`GET_DESCRIPTOR`, `requesttype=768/771`) | Líneas 105-112 | El companion intenta **cambiar la interfaz USB** (modo/gadget) |
| **T5 — Sin ADB** | `net.jsonl` (0.64 MB) **sin puerto 5037**; `process.jsonl` **sin `adbd`** | Búsqueda `5037\|adbd\|gadget\|rndis` = 0 resultados | No se observa handshake ADB ni proceso `adbd` durante la captura |

**Conclusión de la línea temporal:** No hay evidencia de una **solicitud exitosa** de ADB por parte
del PC que el dispositivo acepte. Lo que hay es: (a) el PC **mata** adb al inicio, (b) el companion
toma el USB vía libusb, (c) los reads fallan, y (d) **nunca aparece** un handshake ADB en red ni proceso.

---

## 2. La Respuesta Observada (`ep133` y `SET_INTERFACE`)

| Señal | Valor | Significado técnico |
|---|---|---|
| `usb_bulk_read_ret ep=133 n=77` | Éxito (77 B leídos) | El dispositivo responde puntualmente (p. ej. ACK o estado) |
| `usb_bulk_read_ret ep=133 n=-116` | Fallo repetido | Timeout / dispositivo no responde / modo incorrecto (`🟡` no decodificado) |
| `usb_control_msg request=10` (`SET_INTERFACE`) | Intento de cambio de interfaz | Mecanismo típico para switch de modo USB (RNDIS/ADB/bulk) |
| `usb_control_msg request=6` (`GET_DESCRIPTOR`) | Lectura de descriptors clase | El companion sondea la configuración del dispositivo |

**`🟡 Hipótesis:`** Los fallos `n=-116` en `ep133` podrían indicar que el dispositivo está en un
modo donde **no sirve ADB** (p. ej. `rndis,mass_storage,bulk,acm` según `wait_stock_usb` en el
instalador the third-party framework) y el companion queda esperando datos que no llegan.

---

## 3. Mecanismos the third-party framework que Afectan ADB (Confirmados en Binarios)

De `THIRD-PARTY_ON_DEVICE_Y_RECOVERY.md` §2 y §4 (`libthe third-party framework-native-installer.so` y `pluginloader-bulk`):

| Mecanismo | Evidencia | Relación con la pérdida de ADB |
|---|---|---|
| **`usb_has_adb`** (símbolo en `libthe third-party framework-native-installer.so`) | Confirmado por strings | El instalador **detecta** si hay ADB activo |
| **`wait_stock_usb`** (lee `sys.usb.config == rndis,mass_storage,bulk,acm`) | Confirmado por strings (5 lecturas consecutivas) | Espera una configuración USB "stock" específica; si ADB no está en esa config, no se habilita |
| **`device.adb.temporary` / `device.adb.persistent` / `device.adb.disable`** (RPC PLB1, 37 métodos) | Confirmado en `pluginloader-bulk` (`reltable.request_is_public`) | El the third-party framework puede **habilitar/deshabilitar** ADB persistentemente vía RPC |
| **`the third-party framework_prepare_boot_security`** (`try_set_permissive`, `/dev/mem`) | Confirmado por strings | Modifica el estado de seguridad/boot; `🟡` podría deshabilitar `adbd` |

**`✅ Confirmado:`** the third-party framework tiene la capacidad técnica de gestionar ADB (detectar, esperar USB stock,
y deshabilitar vía RPC). **`🟡` Hipótesis:** En `session-04`, el flujo real que deshabilitó ADB
no fue capturado completo (faltan los RPC `device.adb.*` ejecutados).

---

## 4. Watchdog — Hipótesis Mantenida

| Aspecto | Estado | Evidencia / Falta |
|---|---|---|
| **Watchdog de USB** | `🟡` Hipótesis | Los fallos `ep133 n=-116` repetidos podrían ser un watchdog del companion o del dispositivo |
| **Watchdog de ADB** | `🟡` Hipótesis | Si `adbd` fue lanzado y matado, no hay rastro en `process.jsonl` |
| **Confirmación** | `❌` No confirmado | Se requiere una sesión donde `adbd` esté activo y se observe el kill/watchdog en tiempo real |

**Decisión:** Mantener el watchdog como **hipótesis de trabajo** para explicar por qué ADB no
recupera tras el reflash, pero **no marcarlo como causa confirmada** hasta tener evidencia de
`adbd` siendo terminado.

---

## 5. Estado Final Registrado (Unidad A post-the third-party framework)

- **ADB:** **No funcional / no presentado** durante `session-04`. El companion lo reemplaza con
  comunicación libusb directa.
- **USB:** `ep4` (OUT) activo; `ep133` (IN) con alta tasa de fallo (`n=-116`).
- **Red:** Socket `848` observado (recv 2920/517 B) — companion ↔ dispositivo, no ADB.
- **Post-flasheos (`install2/3`):** `toolya.exe adb --yes` **no se probó** (bloqueado por hardware).

---

## 6. Pendientes para Confirmar / Descartar

1. **`🟡` Decodificar `n=-116`:** ¿Es `LIBUSB_ERROR_TIMEOUT`, un error WinUSB, o interno del companion?
   Requiere comparar con `usb_libusb.jsonl` de una sesión exitosa.
2. **`🟡` Capturar RPC `device.adb.*`:** Buscar en `dumps.jsonl` (46.74 MB) las llamadas PLB1
   `device.adb.disable` / `device.adb.persistent` para ver si the third-party framework las invoca.
3. **`❌` Fase 3 (viva):** Probar `toolya.exe adb --yes` + `adb devices` tras los 6 flasheos
   para ver si ADB vuelve o si `/blackbox/system/the third-party framework/` sobrevive.
4. **`🟡` `sys.usb.config`:** Verificar si la Unidad A quedó con una config USB que excluye ADB
   (requiere `getprop` en vivo o dump de `/vendor/default.prop`).

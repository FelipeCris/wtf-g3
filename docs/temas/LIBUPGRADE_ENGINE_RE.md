# RE — Motor OTA `libupgrade_*` (Engine + Product) de DJI Goggles 3

> **Fecha:** 2026-11-26 · **Fase:** 4.1 (RE profunda, estático) · **Veredicto:** `✅ Confirmado`
> **Método:** Análisis estático (ELF + exports/imports + strings) con `pyelftools`. Sin hardware.
> **Fuente:** `REA-QWEN/work/ota_rootfs/01.00.1400/engine/` (`libupgrade_upgrade.so` 402,432 B; `libupgrade_product.so` 204,008 B).
> **Contexto:** Continúa `LIBEAGLE_MD_UP_RE.md`. `libeagle` es el **módulo/agente**; estas libs son el **motor real** que carga.

---

## 1. Arquitectura del stack OTA (confirmada)

```
libeagle_md_up.so (agente/módulo "eagle")
  └─ carga y llama a →
libupgrade_upgrade.so (ENGINE: 406 exports)
  ├─ paquete: verify/unsign/md5/xml/ab-slot
  ├─ ejecución: popen_run_cmd_and_log
  ├─ comunicación: upgrade_send_*, peers, DUSS CRC16
  └─ carga →
libupgrade_product.so (PRODUCT/LAYER: 135 exports)
  ├─ batería/LED, storage upgrade, FTP, coldreboot/poweroff
  └─ depende de libduml_* (DUML framework: hal, frwk, util, rpc)
```

> **Conclusión:** El agente `libeagle` es un adaptador delgado. Toda la lógica de actualización, verificación, ejecución de comandos y coordinación de dispositivos vive en `libupgrade_upgrade.so` + `libupgrade_product.so`.

---

## 2. `libupgrade_upgrade.so` — El motor (406 exports)

### 2.1 Ejecución de comandos (hallazgo clave)
`libeagle` invoca `upgrade_run_cmd` / `upgrade_run_cmd_retry`. En el motor, la implementación real importa:
- **`popen_run_cmd_and_log`** — ejecuta comandos shell vía `popen` con registro de log.

Esto confirma que los comandos vistos en `libeagle` (`echo --update_package=... > /cache/recovery/command`, `dji_update_engine`, `unrd -s boot.mode ...`) se ejecutan como **shell commands** dentro del proceso de upgrade.

### 2.2 Gestión de paquetes (XML + firma)
- `upgrade_package_mngr_init/deinit/parse/clean` — ciclo de vida del paquete.
- `upgrade_package_verify_image` (1700 B) — verificación de imagen.
- `upgrade_package_unsign_img`, `upgrade_stream_unsign_*` (task/action/final) — **stream unsigning** (desprotección/verificación por flujo).
- `upgrade_package_get_filelist_from_xml` — el paquete usa **XML** para listar archivos.
- Parsing XML vía `duml_util_tinyxml` (`TiXmlDocument`, `TiXmlElement`) desde `libduml_util.so`.
- Nombres de firma: `upgrade_package_get_cfg_sig_file_name`, `upgrade_package_get_cfg_sig_file_path`.

### 2.3 Verificación criptográfica
- **MD5:** `calc_md5`, `md5_init/update/finish`, `calc_md5_range`, `md5_unsign`, `upgrade_abnormal_handle_md5_err`.
- **SHA1:** `base_sha1` (conecta con `get_base_sha1` de libeagle).
- **CRC16:** `duss_util_crc16_verify` (DUSS).
- **Verificación por SoC** (módulos de seguridad): `eagle_up_sec_verify`, `mcu_up_sec_verify`, `qcs8550_up_sec_verify` (Qualcomm), `rk3399_up_sec_verify` (Rockchip). El motor soporta múltiples plataformas; Goggles 3 usa Exynos 9810.
- **Verificación de firmware:** `dji_fw_verify_file_init/update/final` (depende de `libdji_fw_verify_util.so`).

### 2.4 Flujo de upgrade (internal / external / parallel / compatible)
- `upgrade_enter_upgrade`, `upgrade_negotiate_upgrade_info`, `upgrade_check_info_and_upgrade`.
- **Internal:** `internal_upgrade_enter_upgrade`, `internal_upgrade_first_upgrade`, `internal_upgrade_execute_upgrade` (1788 B), `internal_upgrade_thread`.
- **Parallel A/B:** `parallel_upgrade_all` (**4008 B** — la función más grande; upgrade simultáneo de slots A/B).
- **Compatible:** `compatible_upgrade_thread`, `execute_compatible_upgrading_thread`, `upgrade_compatible_upgrading_start`.
- **Continue (tras reboot):** `continue_external_upgrade_action` (3532 B), `continue_internal_upgrade_action`.

### 2.5 Anti-rollback y whitelist
- `upgrade_package_get_current_anti_rollback`, `upgrade_package_get_target_anti_rollback`, `upgrade_package_update_anti_rollback`, `upgrade_notify_update_antirollback`.
- `upgrade_check_version_whitelist`, `upgrade_package_get_whiltelist_upgrade_stat`.

### 2.6 Comunicación / peers / status push
- `upgrade_send_directly`, `upgrade_send_with_async_ack`, `upgrade_send_with_sync_ack_with_op`.
- Peers: `upgrade_compatible_upgrading_add_request_peer`, `upgrade_compatible_upgrading_add_trigger_peer`, `upgrade_status_pushing_add_push_peer`.
- Status push: `upgrade_status_pushing_start_pushing`, `upgrade_status_pushing_push_reboot_status`, `upgrade_status_push_device_mode`.
- HMS/alarmas: `upgrade_hms_alarm`, `upgrade_hms_alarm_by_module_name`.

### 2.7 Herramienta `unrd` (recovery/boot mode)
- `dji_upgrade_get_unrd`, `dji_upgrade_set_unrd`, `dji_get_unrd`, `dji_set_unrd` — gestionan la herramienta `unrd` que `libeagle` invoca (`unrd -s boot.mode recovery/none`).

### 2.8 Tablas de comandos (dispatch)
`up_common_cmd_setflag_tbl`, `up_common_cmd_check_status_tbl`, `up_common_cmd_compatible_up_tbl`, `up_common_cmd_getflag_tbl`, `up_service_cmd_storage_up_tbl` — tablas de despacho de comandos del upgrade center.

---

## 3. `libupgrade_product.so` — Capa de producto (135 exports)

| Categoría | Funciones clave |
|---|---|
| **Batería / LED** | `upgrade_led_control_init`, `get_battery_ratio_val` (576 B), `query_battery_power_threshold`, `upgrade_battery_power_ctrl_init` |
| **Storage upgrade** | `up_local_storage_upgrade_start` (2152 B), `up_remote_storage_upgrade_start` (1856 B), `storage_upgrade_start_action/success_action/failure_action` |
| **Firmware list** | `up_storage_get_local_fw_package_list`, `up_storage_get_firmware_list`, `register_up_storage_get_firmware_list_function` |
| **FTP / Transfer** | `upgrade_enable_ftp`, `upgrade_disable_ftp`, `register_before_ftp_transfer_action_method` |
| **Power / Reboot** | `trigger_device_coldreboot` (528 B), `trigger_device_poweroff` (484 B), `register_power_off_function` |
| **Preconditions** | `check_upgrade_prerequisite` (436 B), `get_upgrade_center_version` (588 B) |
| **Device** | `upgrade_change_device_name` (708 B), `upgrade_set_device_name` |

> **Nota:** La capa de producto gestiona las restricciones físicas (batería, LED, almacenamiento, FTP) durante la actualización.

---

## 4. Flujo completo (síntesis)

1. **Agente** (`libeagle`) recibe la orden de upgrade y valida la config (`self_update_tool`).
2. **Motor** (`libupgrade_upgrade.so`) gestiona el paquete: parsea XML, verifica MD5/SHA1/CRC16, aplica anti-rollback y whitelist.
3. **Ejecución:** El motor construye y ejecuta comandos shell (`popen_run_cmd_and_log`) — incluyendo `dji_update_engine` y el trigger de recovery (`/cache/recovery/command`).
4. **Producto** (`libupgrade_product.so`) supervisa batería, LED, almacenamiento y permite/deshabilita FTP.
5. **Reboot/Continuar:** Tras reboot, `continue_*_upgrade_action` retoma según el estado guardado (`UP_STATE_*`).

---

## 5. Relevancia para el proyecto

1. **`popen_run_cmd_and_log`** es el punto de ejecución real. Si se busca inyectar comandos durante un upgrade, este es el mecanismo.
2. **Stream unsigning + MD5 + XML** definen el formato de paquete verificado. Entender esto permite evaluar si se puede generar/modificar un paquete OTA.
3. **`parallel_upgrade_all`** (4 KB) es la lógica de A/B simultáneo — relevante para entender por qué `antirollback="0"` y cómo se protege (o no) el rollback.
4. **Múltiples SoC** (`qcs8550`, `rk3399`, `mcu`, `eagle`) indican que este motor es multi-plataforma; el módulo `eagle` es específico de este producto.
5. **Fase 5 (Framework):** Para inyectar un módulo propio, habría que implementar la API estándar (`init/prepare/transfer/upgrade/reboot`) y resolver estas dependencias del motor.

---

## 6. Evidencia local

- `REA-QWEN/work/ota_rootfs/01.00.1400/engine/libupgrade_upgrade.so` (402,432 B).
- `REA-QWEN/work/ota_rootfs/01.00.1400/engine/libupgrade_product.so` (204,008 B).
- Análisis generado con `pyelftools` (ver `REA-QWEN/scripts/analyze_libeagle.py` como base).

## 7. Pendiente

- **`libduml_frwk.so`** (2.5 MB) y `libduml_hal.so` (986 KB): el framework DUML de comunicación — analizar si hay protocolos de transporte adicionales.
- **`libupgrade_communication.so` / `libupgrade_common.so`:** no aparecen en el listado extraído; verificar su presencia en vendor o en otras versiones.
- **Dinámico (Fase 3):** Confirmar en vivo cómo `popen_run_cmd_and_log` se invoca y si el proceso de upgrade es killable/injectable.
- **Paquete OTA real:** Analizar la estructura XML de un paquete `IM*H` extraído para mapear los archivos verificados.

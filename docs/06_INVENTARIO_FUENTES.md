# 06 — Inventario Actual de Fuentes en `<REPO_ROOT>`

> **Actualizado:** 2026-11-25 (post-limpieza Nivel 1 + Nivel 2)  
> **Única fuente de verdad documental:** `<REPO_ROOT>\docs\` (más los 2 reportes inmutables del baseline D4 en `snapshots/baseline-20261124/`).

---

## 1. Qué Se Eliminó en la Limpieza del 2026-11-25 (~37 GB Liberados)

| Elemento eliminado | Motivo | Impacto |
|---|---|---|
| `captures/session-20261124-06/` (~18.4 GB, ~178k archivos) | Clon 100 % byte a byte de `captures/session-20261124-04/` | Ninguno (evidencia íntegra en `-04`) |
| Parte USB/PML/Frida fallida de `captures/session-20261124-clean/` (~18.6 GB) | Captura previa sin `libusb-win32`/child-gating (0 dumps Frida) | **Se conservaron intactos `mitm.session.flow` y `mitm-bodies/`** (frontend JS de `the third-party framework.technology`) |
| 46 archivos `.md` dispersos y redundantes/contradictorios (raíz, `analysis/`, `gem/`, `REA-QWEN/`, `capture-kit/`, `env/`, `session-04/`) | Consolidados al 100 % en `<REPO_ROOT>\docs/` | Elimina contradicciones y ruido en búsquedas de agentes |
| `capture-kit/test-results/` (probes 1–7, tests dry-run antiguos) | Dry-run Fase T ya completado y documentado en `docs/03_HISTORIAL_ESFUERZOS.md` | Ninguno |
| `analysis/static/extracted/{manifest_ctx_0x2cfa29.txt,shell_script_0_off0x25792b.txt,rsrc_section.bin}` y `env/static_analysis_appdata.py` | Archivo de 0 B, subconjunto duplicado, íconos y script duplicado | Ninguno |

---

## 2. Mapa Actual de Lo Que Permanece en `<REPO_ROOT>`

### 2.1 Documentación y Control de Versiones (Rastreado en GitHub `visualRea`)
- `README.md` y `.gitignore` (raíz del repo privado `visualRea`, excluye binarios/capturas/backups/cookies).
- **`docs/` (10 archivos — ÚNICA fuente de verdad):**
  - `INDEX.md`, `HANDOFF.md`, `01_ESTADO_ACTUAL.md`, `02_CONOCIMIENTO_CONFIRMADO.md`, `03_HISTORIAL_ESFUERZOS.md`, `04_INGENIERIA_INVERSA_PENDIENTE.md`, `05_PAYLOADS_Y_ARTEFACTOS.md`, `06_INVENTARIO_FUENTES.md`, `temas/PROTOCOLOS_Y_FORMATOS_BINARIOS.md`, `temas/THIRD-PARTY_ON_DEVICE_Y_RECOVERY.md`.

### 2.2 Backups y Snapshots (INMUTABLES — SOLO LOCAL)
| Ruta | Contenido |
|---|---|
| `My Backup/` (~4.8 GB) | Backup ADB original del 23-Nov (`8` mounts `tar`, `manifest.json`, `README.txt`). |
| `snapshots/baseline-20261124/` (~12.7 GB) | Entregable D4 pre-mod: 8 mounts `tar` + **26/26 particiones raw eMMC (`7.29 GiB`)** + `VERIFICATION-D4.md` + `RESTRICTED-FILES-ANALYSIS.md` + `raw_partitions/raw_manifest.json`. |

### 2.3 Capturas Dinámicas (SOLO LOCAL — NO SUBIR A GIT)
| Carpeta | Estado actual y valor |
|---|---|
| `captures/session-20261124-04/` | **Captura maestra de the third-party framework** (`104 MB` pcap, `177,432` dumps Frida, `640` JSON MITM en `mitm.session.flow`, `procmon*.pml`). |
| `captures/session-20261124-clean/` | **Solo MITM conservado** (`mitm.session.flow` + `mitm-bodies/` con 863 archivos): contiene en claro todo el **frontend JS de `the third-party framework.technology`** (`P0.1` ✅ auditado — ver `temas/THIRD-PARTY_FRONTEND_JS_AUDIT.md`). |
| `captures/dji-originalfirm-install/` (I1) | 683.5 MB Bulk IN (`0x85`, exportación `export_list.json`/`iq_log_v1_6.dat`), 0 pushes OUT. |
| `captures/dji-originalfirm-install2/` (I2) | **6 releases `IM*H` en `mitm-bodies/` (4 OTAs en claro `0900`–`1400` + 2 `UFIE`)** y 5 pushes USB (`1.39 GB` pcap). |
| `captures/dji-originalfirm-install3/` (I3) | 1 instalación limpia aislada de `01.00.1600` (`311 MB` pcap + MITM). |

### 2.4 Scripts, Tooling y Evidencia Estructurada
| Ruta | Contenido útil |
|---|---|
| `capture-kit/` | `run-session.ps1`, `stop-session.ps1`, `frida/{master.js,frida_capture.py}`, `mitm/*`, `snapshot/{snapshot.py,dump_raw_partitions.py,diff_snapshots.py}`, `usbpacp/usbpacp.py`. *(Parchear `master.js` y `mitm_addon.py` antes de nuevas capturas).* |
| `env/` | `toolya/toolya.exe`, `platform-tools/platform-tools/adb.exe`, `downloads/Procmon.exe`, `winlibs/`, `static_analysis.py`, `extract_embedded.py`, copias `the third-party framework_*_copy.exe`. |
| `gem/front{1,2,3}/` | Evidencia JSON redactada y artefactos de cápsula (`inventory.json`, `the third-party framework-removal`, `10-bulk.control`, `plugin-goggles-ui.json`, `plb1_unique_exchanges_redacted.json`, `api_*_redacted.json`, `usb_lifecycle_summary.json`). |
| `REA-QWEN/artifacts/` | 12 uploads reconstruidos (`81.76 MB`, 100 % MD5) + `manifest.json`. |
| `REA-QWEN/scripts/` | 42 scripts Python reproducibles (`dji_ws_client.py`, `dji_decode_keys.py`, `imh_*.py`, `flow_*.py`, `dumlv1_parser.py`, `plb1_extract.py`, `usb_firmware_compare.py`, etc.). |
| `REA-QWEN/work/` | Extracciones en disco: `capsule_extracted/`, `goggles_ui/`, `dji_assistant/` (strings PE + JS ASAR), `downloaded/`, `ipk_extracted/`, `strings/`. |
| `analysis/static/` | `report.json`, `appdata/report.json` y `extracted/` (ventanas `manifest_0x2cfa29.txt`, `relay_0x209281.txt`, `shell_0_off0x25792b.txt`, `bootstrap_ctx_*.txt`). |

---

## 3. Limpieza Opcional Pendiente (Solo si Quieres Liberar Más Espacio en el Futuro)

1. **`captures/dji-originalfirm-install{,2,3}/frida/dumps/` (331,229 archivos, ~227 MB):** >99 % ruido IPC de Chromium/Qt (el tráfico USB completo ya está en `usb-bus.pcap`). Eliminarlo acelera drásticamente las búsquedas en disco.
2. **`captures/dji-originalfirm-install{,2,3}/procmon*.pml` (~47.7 GB):** PMLs truncados sin finalizar ya analizados con `flow_pml_*.py`.

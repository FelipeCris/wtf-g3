# 05 — Catálogo Consolidado de Payloads, Comandos, Claves y Artefactos

> **Propósito:** Referencia operativa unificada con todos los comandos, payloads observados (exitosos ✅ y fallidos ❌), claves/hashes verificados, artefactos reconstruidos y scripts reutilizables en `<REPO_ROOT>`.

---

## 1. Artefactos Reconstruidos de the third-party framework (`REA-QWEN/artifacts/`, 100 % MD5 Verificados)

Fuente: `REA-QWEN/artifacts/manifest.json`, `REA-QWEN/analysis/artifact_reconstruction.md`.

### 1.1 Los 12 Uploads Reconstruidos (`session-20261124-04`, `81,756,860 B` totales)
| # | Archivo (`REA-QWEN/artifacts/...`) | Dest | Tamaño (B) | MD5 | Tipo / Propósito |
|---:|---|---|---:|---|---|
| 1 | `vbs00000000000000000000000000000000.tar` | `0x97` | 1,536 | `be911c00...e8f22f10` | TAR symlink → `/system/build.prop` |
| 2 | `the third-party framework-upload-launch-f8b6...the third-party frameworkpart` | `0x5d` | 6,179 | `93770574d75e34d89d1ac6726c939ca8` | Script `#!/system/bin/sh` lanzador de cápsula |
| 3 | `the third-party framework-upload-recovery-f8b6...the third-party frameworkpart` | `0x5d` | 433 | `5b55b98c1f6e07c6445653c4c30856a7` | Ticket `THIRD-PARTY-BOOTSTRAP-RECOVERY-V2` (Ed25519 ✅) |
| 4 | `vbsf8b60077726077dc395ac1cef8feff03.tar` | `0x97` | 3,072 | `540cccd1...66b44e0c` | TAR 4 symlinks (`build.prop`, `sys_perf_common.conf`, `emmc_index`, `latest_flight_system_path`) |
| 5 | `vbrf8b60077726077dc395ac1cef8feff03.tar` | `0x97` | 18,432 | `c867f9c4...ac4d0cea` | TAR helper (`hf8b*.sh` 11,369 B + `nf8b*.txt` + `pf8b*_0..3`) |
| 6 | `vbkf8b60077726077dc395ac1cef8feff03.tar` | `0x97` | 9,216 | `fc2eb498...decf068b` | TAR 16 symlinks disparador en `/blackbox/system/sys_perf/2/` |
| 7 | `the third-party framework-upload-capsule-f8b6...the third-party frameworkpart` | `0x5d` | 4,290,560 | `d351bd1608ec7515a781beab3454a35f` | TAR ustar 19 miembros (extraído en `REA-QWEN/work/capsule_extracted/`) |
| 8 | `the third-party framework-upload-core-f8b6...the third-party frameworkpart` | `0x5d` | 2,520,519 | `e6a0687435c248ca7b68a4e87a4a37d7` | `VARTD001` cifrado (`the third-party framework-core-0.3.156-38460-stable`) |
| 9 | `the third-party framework-upload-files-ready-f8b6...the third-party frameworkpart` | `0x5d` | 39 | `b74e01bb...0cb97ea3` | Señal `FILES f8b60077726077dc395ac1cef8feff03` |
| 10 | `the third-party framework-upload-wrap-f8b6...the third-party frameworkpart` | `0x5d` | 161 | `5a8e6c53...1ceac23c` | Sobre `WRAP <nonce> <iv> <wrapped_key> <tag>` |
| 11 | `the third-party framework-upload-wrap-ready-f8b6...the third-party frameworkpart` | `0x5d` | 36 | `4750a021...6d2ac220` | Señal `GO f8b60077726077dc395ac1cef8feff03` |
| 12 | `the third-party framework-upload-07f7bef3e58ffe35d8cfd0d8.the third-party frameworkpart` | `0x5d` | 74,906,677 | `d746fe4b0632196280a9d6a90358b7ee` | `VARTD001` cifrado (`font-engine-0.5.42`, `dev26`) |

### 1.2 Los 16 Downloads Reconstruidos (`REA-QWEN/work/downloaded/`)
- Desde `0x97` (7): `build.prop` (×2, 2,053 B), `sys_perf_common.conf` (737 B), `emmc_index` (×3, `"2\n"`), `the third-party framework_evidence.json` (280 B, evidencia TEE).
- Desde `0x5d` en `0xDEAD1221` (9): progresión de recibos `the third-party framework-bootstrap-f8b60077726077dc395ac1cef8feff03.json` (`ta-evidence → stage-gui → staged-awaiting-reboot → complete`).

---

## 2. Payloads y Vectores Observados (Exitosos ✅ vs Fallidos ❌)

### 2.1 USB / DUML v1
| Vector / Payload | Canal / Destino | Respuesta observada | Estado |
|---|---|---|:---:|
| Sonda GetVersion (`55 0d 04 33 2a 1f 10 27 40 00 01 c2 4a`, `0x00/0x01`) | `EP 0x04 OUT` → `0x3C` / `0x1F` | Responde 44 B (`"zv902 gl Ver.04"`) en `EP 0x85 IN` | ✅ |
| Transferencia `0x00/0x2A` (`op=0x01` inicio, `op=0x04` bloques 980 B, `op=0x03` MD5) | `0x5D` (the third-party framework) / `0xBC` (DJI oficial) | ACK `0x00`; 100 % verificado en the third-party framework (`81.76 MB`) y DJI (`288 MB` `IM*H`) | ✅ |
| Reboot `0x00/0x0B` (14 bytes `0x00`) | `0x0A → 0x3C` | ACK `0x00`, desconexión USB `-EIO` a 207–212 ms, retorno tras ~15.1 s | ✅ |
| Gestión `/data/export/` `0x50/0x10` (`op=1,2,5,8`) | `0x0A → 0x97` | 55/55 respuestas OK (importación/extracción de TARs y copia a `exported/`) | ✅ |
| Canal `PLB1` (`0x3F/0x7F`, 12 métodos en captura) | `0x0A → 0x1E` | 93/93 respuestas `"ok": true` (12 timeouts iniciales antes de arrancar `the third-party framework-core`) | ✅ |
| `toolya.exe adb --yes` (DUML `cmd_id 0x64`) en **stock pre-the third-party framework** | USB stock | Habilita `adb` root (`uid=0`, `u:r:su:s0`) | ✅ |
| `toolya.exe adb --yes` tras instalar the third-party framework `0.3.156` | USB post-the third-party framework | Sin re-enumeración `ff/42/01`; `device.access.status` muestra `authorized=false, watchdog.running=true` | ❌ |
| Sondas en interfaces USB `IF 3, 5, 6, 7` (EPs `0x03/05/06/07`, 13 B) | `MI_03/05/06/07` | 100 % `USBD_STATUS_CANCELED` (`0xc0010000`), 0 bytes en IN | ❌ |

### 2.2 HTTP / HTTPS (the third-party framework y DJI Assistant 2)
| Endpoint / Payload | Origen | Respuesta observada | Estado |
|---|---|---|:---:|
| `OPTIONS` / `POST http://127.0.0.1:17843/v1/pairing/discover` (`{"nonce":"..."}`) | Opera → Companion `PID 3216` | `204` / `200` JSON (`pairing → paired → waiting → pairing → paired`) | ✅ |
| `POST https://the third-party framework.technology/v1/me/companion-pairings/{inspect,confirm}` | Opera (`cookie-csrf-v2`) | `200 OK` | ✅ |
| `POST https://the third-party framework.technology/v1/me/companions/<id>/device-jobs` (`sealed-core-bootstrap`, `sealed-plugin-install`, `device-reboot`) | Opera | `200 OK` + job async monitoreado en `GET /v1/me/companions?view=current` | ✅ |
| `POST .../jobs/<id>/storage-consent` (`{"nonce":"...","consent":true}`) | Opera | `200 OK` `{"accepted":true}` (libera 314.6 MB / 5 archivos) | ✅ |
| `GET https://terra-2-g-a.djicdn.com/.../zv902_*.sig?auth_key=...` (HTTP `200` y `206`) | `DJIService.exe` | 116 respuestas válidas (15 objetos `IM*H`, TTL `auth_key` = 7,200 s) | ✅ |
| `POST https://mydjiflight.dji.com/api/v2/register_device` y `user/user_type` | `DJIService.exe` | `400` (`app check fail` / `token error`) — no bloquea descargas CDN | ❌ |

### 2.3 WebSocket Local DJI Assistant 2 (`ws://localhost:19870/general`)
- **Prueba local verificada (`REA-QWEN/scripts/dji_ws_client.py --selftest`):** ✅ cifrado/descifrado AES-256-CBC (IV=0, PKCS7, Base64) OK con:
  - `ENC_KEY = "‹keyvault:ws_secret_key_enc›"` *(valor redactado por política de privacidad; obtén el tuyo con `secrets/keyvault.py` / extracción en `secrets/README.md`)*
  - `DEC_KEY = "‹keyvault:ws_secret_key_dec›"`
- **Prueba viva contra `DJIService.exe` (`--demo`, `get_file_list`, `download_file_list`):** 🟡 Pendiente (Prioridad P1.1).

---

## 3. Hashes y Claves Críticas de Referencia Rápida

| Elemento | Valor exacto |
|---|---|
| `D:\Descargas\the third-party framework-companion.exe` (GUI, 3,171,840 B) | SHA-256 `cf0131318059b00595ccf8ce1697e7c3324364e2013e0cf8a3a66efc6b7ea764` |
| `AppData\...\0.1.20-...\the third-party framework-companion.exe` (Relay, 2,531,840 B) | SHA-256 `484c3935c482b5a0b3b33806a3994e7c30bf3906b22feeb056c913057ac89774` |
| `libusb0.dll` (86,016 B, libusb 0.1) | SHA-256 `4f18b5d2c28aa66b648c8683c6d09b52b92cbbee85984bbefad5f38a64bc2a14` |
| `/vendor/lib64/gps.default.so` (stock Goggles 3 FW `38460`) | SHA-256 `57a7043d91e83775ac792c641e122f5cfc61703ce01225d068bc6d34dda79cfe` |
| `core.pub` (Ed25519 32 B) | `bfbe2eed5a03ce3a0fed40b3638f7a9ded466d874c01720801392af3b1bf5180` |
| `packages.pub` (Ed25519 32 B) | `f80d76b75b8a6f44b41f2c1e8b7833d0a8052c4e0f57c3ad19f5c5002dc78112` |
| `recovery.pub` (Ed25519 32 B) | `0a255b7f8dc823cc132b937bcc271944b3e9d5db11e350ee66d7f181c74146d3` |
| `delegated_pub` `VPSIGN01` (`font-engine`) | `2e4e250e307ee1ff17b64cf07dff069c7e5749618b2bf45563958c34e2ec4588` |
| `standard.the third-party frameworkbundle` (963,205 B) | SHA-256 `fab1a8d3d84fbbbcca8f88d057db53e0ec42bd8e66efe608dee1ef24564b0553` |
| `libgoggles_ui.so` (526,160 B) | SHA-256 `77e608bbeb4184b4e1ced3bac733e1203e5cc11020ab7435e89c5b8ad1b65430` |
| `libthe third-party framework-native-installer.so` (2,733,760 B) | SHA-256 `a2c541c00bf1b23d3dc8b0f58b0d2d4e6f24101707dffc120edbb95db9261216` |
| `zv902_2805` `01.00.1600` (`UFIE`, 288,007,328 B) | SHA-256 `3c9efe2a...7ce841b`, MD5 `1a0d019d...1e09` |

---

## 4. Comandos Útiles y Scripts Reutilizables

### 4.1 Operaciones de Kit de Captura y Dispositivo
- **Activar ADB stock:** `<REPO_ROOT>\env\toolya\toolya.exe adb --yes`
- **Tomar snapshot espejo:**
  ```powershell
  python <REPO_ROOT>\capture-kit\snapshot\snapshot.py take --out "<REPO_ROOT>\snapshots\<nombre>" --adb "<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe"
  ```
- **Volcar 26 particiones raw eMMC:** `python <REPO_ROOT>\capture-kit\snapshot\dump_raw_partitions.py`
- **Comparar snapshots:** `python <REPO_ROOT>\capture-kit\snapshot\diff_snapshots.py <dir_a> <dir_b>`
- **Lanzar / detener sesión 5 capas (Admin):** `<REPO_ROOT>\capture-kit\run-session.ps1` / `stop-session.ps1` *(corregir antes `master.js` y `mitm_addon.py`)*
- **Higiene Windows (verificar proxy, cert MITM y driver USB):**
  ```powershell
  netsh winhttp show proxy
  Get-ChildItem Cert:\CurrentUser\Root | Where-Object { $_.Subject -like "*mitmproxy*" }
  Get-PnpDevice -InstanceId "*VID_2CA3*PID_0020*" | Format-Table Status, Class, FriendlyName, InstanceId -AutoSize
  ```

### 4.2 Scripts de Análisis Disponibles (`REA-QWEN/scripts/`, 42 scripts)
- **DJI Assistant 2 / Ruta E (`dji_*`, 11 scripts):** `dji_ws_client.py` (cliente WS cifrado `--selftest`/`--demo`), `dji_decode_keys.py`, `dji_asar_{list,extract,extract2}.py`, `dji_pe_analysis.py`, `dji_{js_search,search_crypto,ws_analyze,cache_scan,log_scan}.py`.
- **Formato `IM*H` v2 (`imh_*`, 2 scripts, stdlib):** `imh_inventory.py`, `imh_scan.py` (`--zip-crc`).
- **Correlación multi-fuente (`flow_*`, 8 scripts, ejecutar con `python -I`):** `flow_{mitm_timeline,small_bodies,cfg_manifest,frida_profile,usb_pcap_summary}.py`, y parsers de `.pml` sin finalizar `flow_pml_{coverage,scan,agg}.py`.
- **USB / DUML / Frida (`usb_*`, `frida_*`, the third-party framework):** `dumlv1_parser.py`, `plb1_extract.py`, `reconstruct_artifacts.py`, `analyze_capsule.py`, `extract_goggles_ipk.py`, `usb_pcap_sample.py`, `usb_firmware_compare.py`, `frida_dump_profile.py`.
- **Análisis PE estático (`env/`):** `env/static_analysis.py`, `env/extract_embedded.py`.

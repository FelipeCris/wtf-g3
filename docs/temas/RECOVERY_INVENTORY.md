# Inventario de Recuperación — Unidad A (`e3t_zv902`, serial `987654321ABCDEF`)

> **Propósito:** Respuesta a Q1 — qué archivos de las gafas del usuario (Unidad A, post-the third-party framework)
> se pueden recuperar ahora y qué falta. Basado en la **baseline pre-the third-party framework** inmutable
> `snapshots/baseline-20261124/` (capturada 2026-11-25, FW `10.00.67.17` / `01.00.1600` / build `38460`).
>
> **Regla de certeza:** `✅ Confirmado` (evidencia en disco), `🟡 Hipótesis/Parcial`, `❌ Descartado`.

---

## 1. Resumen de Cobertura

| Capa | Contenido | Tamaño / Archivos | Estado |
|---|---|---|---|
| **`files/` (extracción `tar`)** | 8 mounts (`system`, `vendor`, `blackbox`, `data`, `cache`, `vendor`, `factory_data`, `cali`, `blackbox_upgrade`) | **2,642 archivos** + 167 `.symlink` (4.84 GB en `archives/`) | `✅` Disponible, pero **69 rutas bloqueadas** por SELinux `u:r:su:s0` |
| **`raw_partitions/`** | 26/26 particiones eMMC (`blockdev --getsize64` verificado) | **7.29 GiB** | `✅` Sin errores; **ext4/exFAT sin cifrar** (`ro.crypto.state=unsupported`) |
| **OTA oficial (`IM*H` v2)** | `01.00.0900`–`01.00.1400` (ZIP en claro) / `01.00.1500`–`1600` (UFIE) | Variable | `✅` 0900–1400 extraíbles; `❌` 1500–1600 cifrados |

**Conclusión principal:** La baseline cubre el **sistema de archivos completo** (system/vendor/blackbox/data)
y las **particiones raw** que el `tar` bloqueaba. Lo que **no** se recupera es el **rootfs `/`**
(~10 MB, fuera de los 8 mounts), la **microSD** (`/mnt/media_rw/sdcard0`, ~40 GB, exFAT) y las
particiones **`normal` / `scp` / `tos`** (contenedores `IM*H` cifrados `PRAK`+`TBIE`).

---

## 2. Tabla por Grupo / Partición

### 2.1 Mounts extraídos (`files/` — 2,642 archivos)
| Mount | Archivos | Tamaño `.tar` | Bloqueos SELinux (rutas `Permission denied`) | Recuperable vía `raw`? |
|---|---:|---:|---|---|
| `system` | 1,735 + 167 symlink | 613,968,896 B | **29** (`etc/selinux/*` 8, `bin/*` 20 incl. `adbd`, `xbin/su`) | `✅` Sí — `system_2.img` (slot B, 624 MiB) / `system.img` (slot A) |
| `vendor` | 271 | 86,718,976 B | 0 | `✅` Sí — `vendor_2.img` / `vendor.img` |
| `blackbox` | 359 | 3,807,787,008 B | **6** (`flyctrl/FLY-0460-01..06.DAT`) + 2 (`upgrade/{backup,signimgs}`) + 1 (rotación vuelo) | `✅` Sí — `blackbox.img` (3.97 GiB) |
| `data` | 67 | 40,850,944 B | **12** (`anr`, `vendor`, `tombstones`, `ota`, `media`, `property`, `camera/...`, `misc/*`) | `✅` Sí — `userdata.img` (512 MiB) |
| `cache` | 10 | 2,238,976 B | **5** (`upgrade_info`, `init_part_done`, `upgrade_test/*`) | `✅` Sí — `cache.img` (336 MiB) |
| `blackbox_upgrade` | 4 | 288,233,472 B | **2** (`backup`, `signimgs`) | `✅` Sí — `upgrade.img` (612 MiB) |
| `factory_data` | 7 | 359,936 B | 0 | `✅` Sí — `factory.img` (16 MiB) |
| `cali` | 22 | 1,012,224 B | 0 | `✅` Sí — `cali.img` (16 MiB) |

### 2.2 Particiones raw (`raw_partitions/` — 26/26 OK, 7.29 GiB)
| Partición | Tamaño | Contenido | Estado de recuperación |
|---|---:|---|---|
| `media.img` | 146,780,160 B | Memoria interna (`/mnt/media_rw/emulated`, exFAT) | `✅` En claro, recuperable |
| `system_2.img` / `system.img` | 624 MiB c/u | Rootfs `system` (slots A/B) | `✅` En claro |
| `userdata.img` | 512 MiB | `/data` | `✅` En claro |
| `cache.img` | 336 MiB | `/cache` | `✅` En claro |
| `upgrade.img` | 612 MiB | `/blackbox/upgrade` | `✅` En claro |
| `vendor_2.img` / `vendor.img` | 144 MiB c/u | `/vendor` (slots A/B) | `✅` En claro |
| `blackbox.img` | 3.97 GiB | `/blackbox` (logs de vuelo) | `✅` En claro |
| `factory.img` / `cali.img` | 16 MiB c/u | Factory / calibración | `✅` En claro |
| `factory_raw.img`, `cali_raw1/2.img` | — | Raw bajo nivel (`UNR0`) | `✅` Capturado |
| `gpt.img`, `env.img`, `panic.img`, `meta_raw.img` | — | Tabla de particiones / entorno / panic | `✅` Capturado |
| `mmcblk0boot0/1.img` | 4 MiB c/u | Boot hardware | `✅` Capturado |
| `normal` / `normal_2` | — | Contenedor `IM*H` v2 | `❌` **Cifrado `PRAK`+`TBIE`** (enc=4) |
| `scp` / `scp_2` | — | Contenedor `IM*H` v2 | `❌` **Cifrado `PRAK`+`TBIE`** |
| `tos` / `tos_2` | — | Contenedor `IM*H` v2 | `❌` **Cifrado `PRAK`+`TBIE`** |

---

## 3. Qué Está Disponible Ahora (Unidad A)

**`✅ Confirmado` — Recuperable localmente sin hardware:**
- **Sistema completo** (`system` + `vendor`): 1,735 archivos de `system` + 271 de `vendor` + raw.
- **Blackbox completo** (359 archivos, 3.97 GiB): logs de vuelo `flight0499/0500`, `cam.log`, `boot_list.json`.
- **Data/cache/upgrade** con las rutas que `tar` bloqueaba (recuperadas de `userdata.img`, `cache.img`, etc.).
- **Memoria interna** (`media.img`, exFAT 146 MB).
- **Boot/GPT/env/panic** bajo nivel.

**`✅ Confirmado` — Suplemento vía OTA oficial (`IM*H` v2 en claro):**
- `01.00.0900`, `01.00.1000`, `01.00.1300`, `01.00.1400`: ZIP OTA Android en claro
  (`system.new.dat.br`, `vendor.new.dat.br`, `update-binary`, `updater-script`, `libeagle_md_up.so`).

---

## 4. Qué Falta / No Es Recuperable (Unidad A)

| Ítem | Tamaño estimado | Razón | Estado |
|---|---:|---|---|
| **Rootfs `/`** | ~10 MB usados | Fuera de los 8 mounts `tar`; no incluida en `raw_partitions` como partición legible | `🟡` Parcial — requiere build oficial o partición específica |
| **MicroSD (`sdcard0`)** | ~40 GB | exFAT; no volcado en `raw_partitions` (excluido `mmcblk1*`) | `❌` No capturado |
| **`normal` / `scp` / `tos`** | Variable | Cifrados `PRAK`+`TBIE` (`enc=4`); sin claves | `❌` Cifrado |
| **OTA `1500`/`1600`** | Variable | Cifrado `UFIE` | `❌` Cifrado |

---

## 5. Nota de Procedencia y Verificación

- **Fuente de verdad:** `snapshots/baseline-20261124/VERIFICATION-D4.md` (comparación bit a bit vs `My Backup`).
- **Encrypted rootfs:** `normal_2` (slot B) es `PRAK`+`TBIE` (`enc=4`); ver `RESTRICTED-FILES-ANALYSIS.md`.
- **Sin cifrado ext4:** `ro.crypto.state=unsupported` confirmado; todas las particiones `ext4`/`exFAT` son legibles en claro.
- **Inmutable:** `My Backup/` y `snapshots/baseline-20261124/` son solo lectura; no modificar.

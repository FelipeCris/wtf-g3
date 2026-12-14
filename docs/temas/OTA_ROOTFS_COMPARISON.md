# Comparación RootFS OTA — `libeagle_md_up.so` y `dji_sys` (0900–1400)

> **Fecha:** 2026-11-26  
> **Objetivo:** Verificar presencia, ruta y variación de `libeagle_md_up.so` y del binario `dji_sys` en la partición `system` de las versiones OTA de Goggles 3 (`e3t_zv902`).  
> **Método:** Extracción del payload IM\*H → reconstrucción ext4 con `sdat2img` → listado con 7-Zip (`Type = Ext`) → extracción y hash de objetivos.  
> **Alcance:** Solo partición `system`. El carving de `dji_system.bin` y otras libs queda como tarea separada.

---

## 1. Pipeline de reconstrucción

Los `.dat` de estas OTA **no son imágenes ext4 directamente montables** ni sparse estándar. Son el "new data" del formato Android OTA (bloques discontinuos descritos por `*.transfer.list`).

Proceso verificado (lectura solo):

```
IM*H payload (.bin en captures)
  → ota_extract_rootfs.py      # unzip + Brotli (.dat.br → .dat)
  → system.new.dat + system.transfer.list
  → sdat2img transfer.list new.dat out.img   # reconstruye el ext4 completo
  → 7z l out.img                # "Type = Ext", "Label = system"
```

- **7-Zip 26.06** reconoce la imagen reconstruida como `Ext` (cluster 4096, inode 256, label `system`, features: `FILETYPE EXTENTS FLEX_BG`).
- **`debugfs` 1.47.2** y la lib `ext4` (Python) **fallan** sobre el `.new.dat` crudo (lee la tabla de inodos en la posición equivocada; el inode raíz aparece como archivo regular). Solo funcionan sobre la imagen reconstruida por `sdat2img`.

> ⚠️ Nota: `sdat2img` corre en WSL; las rutas Windows `D:\...` deben pasarse como `/mnt/d/...`.

---

## 2. Tabla comparativa — partición `system`

| Versión | Token | `system.new.dat` | Imagen reconstruida | Inventario (líneas) | Inventario completo |
|---|---|---:|---:|---:|---|
| 01.00.0900 | `ftyv52` | 559,882,240 B | 654,311,424 B | 2,029 | ✅ Sí |
| 01.00.1000 | `v7nk0w` | 562,884,608 B | 654,311,424 B | 2,029 | ✅ Sí |
| 01.00.1300 | `vhyaja` | 574,668,800 B | 654,311,424 B | 2,032 | ✅ Sí |
| 01.00.1400 | `gbtloc` | 574,877,696 B | 654,311,424 B | 2,032 | ✅ Sí |

Las cuatro reconstruyen correctamente a ext4 y el listado de 7-Zip termina sin errores de estructura (solo la advertencia normal "data after the end of archive" por ser imagen de disco).

---

## 3. Presencia de objetivos

### `libeagle_md_up.so` — PRESENTE en las 4 versiones

Ruta exacta en todas: **`lib64/libeagle_md_up.so`**

| Versión | Tamaño | SHA-256 |
|---|---:|---|
| 0900 | 68,184 B | `ADBEDA974C607ECCB8FF00A7A50EDEBA6B1E5430670DFFD6BE2918CE146FA139` |
| 1000 | 68,184 B | `ADBEDA974C607ECCB8FF00A7A50EDEBA6B1E5430670DFFD6BE2918CE146FA139` |
| 1300 | 68,184 B | `ADBEDA974C607ECCB8FF00A7A50EDEBA6B1E5430670DFFD6BE2918CE146FA139` |
| 1400 | 68,184 B | `ADBEDA974C607ECCB8FF00A7A50EDEBA6B1E5430670DFFD6BE2918CE146FA139` |

> **✅ Confirmado:** El archivo existe en las cuatro particiones system y es **byte-idéntico** en todas (mismo SHA-256 completo).

Librerías relacionadas presentes en `lib64/` (0900):
- `libOmxEagleC2d.so` (68,568 B)
- `libstandard_v2_md_up.so` (68,136 B)
- `libsubdev_md_up.so` (68,144 B)
- `libstandard_md_up.so` (68,128 B)
- `libeagle_md_up.so` (68,184 B)

### `dji_sys` — PRESENTE, pero VARÍA en tamaño/hash

Ruta exacta en todas: **`bin/dji_sys`**

| Versión | Tamaño | SHA-256 (prefijo) | Delta vs 0900 |
|---|---:|---|---|
| 0900 | 1,718,464 B | `66BC538ABA6DD7BD...` | — |
| 1000 | 1,718,464 B | `BDD7D0497C4AD252...` | mismo tamaño, distinto binario |
| 1300 | 1,718,472 B | `9DCFA81C7057C055...` | +8 B |
| 1400 | 1,718,432 B | `4AFEDC830CD4D557...` | −32 B |

> **✅ Confirmado:** `bin/dji_sys` está presente en las cuatro versiones, pero **cambia en cada una** (tamaño y hash distintos). No es un binario estático.

Archivos de arranque relacionados (`bin/`, `etc/init/`):

| Archivo | 0900 | 1000 | 1300 | 1400 |
|---|---|---|---|---|
| `bin/start_dji_system.sh` | 1,157 B | 1,157 B | 1,212 B | 1,212 B |
| `bin/start_dji_system_k2.sh` | 490 B | 490 B | 490 B | 490 B |
| `bin/start_dji_camera.sh` | — | — | 444 B | 444 B |
| `etc/init/dji_system.rc` | 196 B | 196 B | — | — |

---

## 4. Veredicto por versión (criterio solicitado)

| Versión | ¿Archivo encontrado? | ¿Referencias documentadas? | ¿Inventario completo? | Veredicto |
|---|---|---|---|---|
| 0900 | ✅ Sí (`lib64/libeagle_md_up.so`, `bin/dji_sys`) | ✅ Sí (lista de dependencias + JSON `op_lib_name` + scripts) | ✅ Sí (2,029 entradas) | **Verificado** |
| 1000 | ✅ Sí | ✅ Sí | ✅ Sí (2,029 entradas) | **Verificado** |
| 1300 | ✅ Sí | ✅ Sí | ✅ Sí (2,032 entradas) | **Verificado** |
| 1400 | ✅ Sí | ✅ Sí | ✅ Sí (2,032 entradas) | **Verificado** |

Ninguna versión requiere la cláusula "presencia no verificada" (inventario incompleto) ni "no encontrado en la partición system revisada" (inventario completo pero ausente): en las cuatro el archivo está presente y el árbol se listó completo.

---

## 5. Referencias documentadas

Antes de esta reconstrucción, el carving sobre el `.dat` crudo solo encontraba **referencias** a `libeagle_md_up` (listas de dependencias ELF y configs JSON con `"op_lib_name"`), sin poder resolver el archivo. Ahora se confirma que esas referencias apuntan a:

- **Objetivo real:** `lib64/libeagle_md_up.so` (presente e idéntico en 0900→1400).
- **Binario asociado:** `bin/dji_sys` (subsistema DJI; varía por versión).
- **Scripts de arranque:** `start_dji_system.sh`, `start_dji_system_k2.sh`, y desde 1300 también `start_dji_camera.sh`.

---

## 6. Evidencia local (NO se sube al repo)

Archivos pesados y binarios extraídos se mantienen en carpetas ignoradas:

```
REA-QWEN/work/ota_rootfs/01.00.0900/system_recon.img   (654 MB)
REA-QWEN/work/ota_rootfs/01.00.0900/system_inventory.txt
REA-QWEN/work/ota_rootfs/01.00.0900/extracted/libeagle_md_up.so
REA-QWEN/work/ota_rootfs/01.00.0900/extracted/dji_sys
... (ídem para 1000, 1300, 1400)
```

Se publica únicamente este documento y los scripts (`ota_extract_rootfs.py`, `ota_scan_version.ps1`, `ext4_list.py`).

---

## 7. Scripts utilizados

| Script | Propósito |
|---|---|
| `REA-QWEN/scripts/ota_extract_rootfs.py` | IM\*H → ZIP → Brotli → `.dat` |
| `REA-QWEN/scripts/ota_scan_version.ps1` | `sdat2img` + `7z l` + escaneo de objetivos + extracción |
| `REA-QWEN/scripts/ext4_list.py` | Intento de listado directo con lib `ext4` (limitado; ver §1) |

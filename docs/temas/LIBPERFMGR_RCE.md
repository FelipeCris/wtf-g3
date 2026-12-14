# RE — `libperfmgr.so` + `sys_perf_monitor` (capa de rendimiento / vector RCE)

> **Fecha:** 2026-11-26 · **Fase:** 4.1 (RE estática) · **Veredicto:** `✅ Confirmado` (implementación) / `🟡 Hipótesis` (cadena del exploit)
> **Método:** ELF + exports/imports + strings + configs JSON. Sin hardware.
> **Fuentes:** `REA-QWEN/work/ota_rootfs/01.00.1400/system_libs/` (`libperfmgr.so` 200,208 B; `sys_perf_monitor` 69,088 B; `commands.json` 16,484 B) extraídos de `system_recon.img` (partición `system`).

---

## 1. Contexto: de `dji_sys` al motor de rendimiento

`dji_sys` (ver `DJI_SYS_RE.md`) importa `android::perfmgr::HintManager::*` y registra `PerformanceManagerService`. La implementación real vive en **`libperfmgr.so`** (200 KB, 397 exports). Este doc documenta esa implementación y el daemon asociado `sys_perf_monitor`.

> **Nota del INDEX:** El vector RCE conocido es `sys_perf` / `android::perfmgr` / `ktop.log`. Esta capa es donde se materializa.

---

## 2. `libperfmgr.so` — Implementación de `HintManager` / `Node`

### 2.1 Pipeline de parseo y aplicación (tamaños en bytes)
| Función | Size | Rol |
|---|---|---|
| `HintManager::ParseNodes` | **5332** | Parsea la estructura de nodos desde JSON |
| `HintManager::ParseActionsInfo` | **4892** | Construye `map<string, vector<NodeAction>>` |
| `HintManager::ParseActions` | **4192** | Parsea acciones por nodo |
| `Node::Update` | **2352** | Aplica los valores/acciones al nodo (escribe al path/fd) |
| `NodeLooperThread::Request` | 876 | Solicita la aplicación de acciones en el hilo looper |
| `NodeLooperThread::Cancel` | 616 | Cancela una solicitud |
| `HintManager::DoHint` | 624 | Entry point para aplicar un hint |
| `HintManager::GetFromJSON` | 1112 | Carga y parsea el JSON de configuración |

### 2.2 Motor de JSON (jsoncpp estático)
La librería incluye el parser/serializer `Json::*` completo (`Json::Reader`, `Json::Value`, `Json::StyledWriter`, `Json::FastWriter`, `Json::Path`). El config de hints (`/system/etc/powerhint.json` según `dji_sys`) se parsea con jsoncpp.

### 2.3 Atributos de `Node` (membros/símbolos)
- `Node::dbg_file_path_` y `Node::kmsg_log_path_` — paths de log (este último conecta con `ktop.log` / kernel msg log del INDEX).
- `Node::GetPath` / `GetValuesByIndex` / `GetValues` / `GetDefaultIndex` / `GetResetOnInit` — propiedades del nodo (path de sysfs/interfaz, valores por índice).
- `Node::GetHoldFd` — el nodo mantiene un **file descriptor** abierto (probablemente sobre la interfaz de rendimiento/sysfs que controla).

> **Interpretación:** Cada "nodo" representa una interfaz de rendimiento (ej. cpufreq, thermal, GPU) con un path y una tabla de valores. `Update` escribe el valor seleccionado en ese path/fd. Si el JSON de entrada es controlable y `Update` no valida el path destino, hay una superficie de ataque.

### 2.4 Importación de `android::base`
`ReadFileToString`, `WriteStringToFd`, `LogMessage`, `GetMinimumLogSeverity` — lectura/escritura de archivos y logging de Android base.

---

## 3. `sys_perf_monitor` — Daemon de control (cgroups + shell)

Binario ejecutable (solo exports de linker: `_end`, `_edata`, `__bss_start`). **69 KB**.

### 3.1 Imports críticos
- **Cgroups:** `cg_create_pid_group`, `cg_add_proc_to_group`, `cg_write_cgroup_attr` — crea grupos de cgroup, añade PIDs y escribe atributos (cpu/memory limits).
- **Shell:** **`system`** — ejecución de comandos shell.
- **FS/Parseo:** `fopen`, `fscanf`, `access`, `chdir`, `mkdir`, `opendir`, `atoi`, `atof`.

> **Rol:** Es el monitor/daemon que aplica políticas de rendimiento (limitaciones de CPU/memoria por grupo de procesos) y puede lanzar comandos de shell (`system`). Probablemente es el cliente que habla con `PerformanceManagerService` (vía binder/socket local) y ejecuta las acciones definidas en el JSON.

---

## 4. `commands.json` — Tabla de enrutamiento de comandos DJI

No es el config de perf; es la **tabla de dispatch inter-módulos** (296 líneas). Define por módulo (`camera`, `fc`, `gimbal`, `rc`, `hdvt`, `vision`, `djiflight`, `bvision`, `ads_b`, `hms`, `simulator`, `remote_battery`, `ui`, `dm368`, `special`, `thirdflight`, `common`, `glass`, `extend`, `wlm`, `lte`, `smart_func`) qué `cmdid` tienen comportamiento `yes`/`no`/`null`/`not_impl`/`skip` para `req` y `ack`, con `flags` (`async`/`zero`).

> **Relevancia:** Muestra la arquitectura de mensajería del sistema. El módulo `glass` (las gafas) tiene cmdids `0x05`, `0xDB`, `0x08`, `0x24`-`0x35`, `0x51`, `0x52` con `req/ack=yes`. Esto define qué comandos el sistema acepta de cada submódulo.

---

## 5. Síntesis de la superficie de ataque (RCE `sys_perf`)

```
powerhint.json (config JSON)
   ↓ parseado por jsoncpp
HintManager::ParseNodes / ParseActionsInfo / ParseActions
   ↓ construye Node con path + valores + fd
Node::Update  → escribe a path/fd (sysfs/interfaz de rendimiento)
   ↓
NodeLooperThread::Request (aplicación asíncrona)
   ↓ (cliente)
sys_perf_monitor (cgroups + system() shell)
```

**Puntos críticos identificados (`✅` estructura / `🟡` exploit):**
1. **`Node::Update` (2352 B)** aplica acciones a paths definidos en JSON — si el JSON es inyectable, se controla qué paths se escriben.
2. **`sys_perf_monitor::system()`** ejecuta shell — posible punto de ejecución de comandos maliciosos si el input de la acción es controlable.
3. **`Node::GetHoldFd`** mantiene FDs abiertos sobre interfaces de sistema — manipulación de estado.
4. **`kmsg_log_path_` / `dbg_file_path_`** — los logs (`ktop.log`) pueden ser el vector de exfiltración o la pista forense del exploit.

> **Pendiente de confirmar dinámicamente (Fase 3):** Cómo `sys_perf` (el exploit) logra que `sys_perf_monitor` o `Node::Update` ejecute una cadena de comandos arbitraria, y si `powerhint.json` es reemplazable/reescrutable desde el proceso atacado.

---

## 6. Pendiente / siguiente

- **`bin/perf` (8,695,224 B):** `🟡 Hipótesis` — el binario grande de perf probablemente contenga el cliente de benchmark/exploit, **pero no se confirmaron imports/strings ni vínculo con `libperfmgr.so`**. No marcar como parte del vector RCE hasta analizarlo.
- **`powerhint.json` real:** localizar y extraer el config de hints (no aparece como `powerhint.json` en el inventario; puede estar en otra ruta o generarse).
- **`libduml_rpc.so` / `libduml_dn.so` / `libduml_payload.so`:** ✅ Analizados y cerrados en `LIBDUM_PROTOCOL_CORRELATION.md` (rpc = despacho/ACK sobre ICC; dn = registro/nodos; payload = negociación de canales/FTP/IP).
- **Dinámico (Fase 3):** Confirmar el flujo exacto `sys_perf` → `PerformanceManagerService` → `system()`/`Node::Update`.

# USB_CAPTURE_TOOL — "tcpdump de USB" para las gafas (usbmon + frida)

Bitácora del frente. Alcance: G3 `e3t_zv902`, fw `01.00.1600`/`1400`, build `38460`.
Herramienta de diagnóstico general de **captura de tráfico USB en las gafas**, read-only,
para analizarlo en el PC. Dos usos reales:

- **Pipeline analógico propio:** ver URBs, drops y tamaños reales del daemon `s2_sdr_daemon`
  sobre `usbfs` (interfaz 10 / endpoint `0x8b` del hook del M7, y la iface bulk stock 7 / EP
  `0x88` del framework de terceros — ver `FMS1_PRODUCER_RE.md`).
- **Interoperabilidad (equipo propio de Felipe):** observar el arranque del módem Sparrow2
  (`brload`/`fastboot`; BootROM `2ca3:0040` y LK fastboot `18d1:d00d`) para recuperar
  **localmente** el firmware que el cargador del tercero entrega **ya en claro** (vía
  recomendada de `HANDOFF_SEALED_OBJECT.md`) y compararlo con el stock (parche vs nuevo).

El firmware capturado y cualquier carga **nunca** se suben a git: solo la herramienta, su
documentación y, como mucho, hashes/tamaños.

Rama de trabajo: worktree del agente (no push/merge; lo integra el coordinador).

## Reglas de este frente

- No tocar hardware: las capturas en gafas las ejecuta Felipe.
- Solo lectura del bus. No inyectar ni modificar tráfico. No dejar residuos en las gafas salvo
  temporales propios que se borran.
- Capturas a carpeta IGNORADA por git: `framework/sdr/build/usbcap/` (`build/` está en
  `.gitignore`, confirmado con `git check-ignore`). Nunca subir capturas ni firmware; límite
  5 MiB/archivo; nada de `git add -f`, `--no-verify`, `-A`.
- adb siempre por ruta completa `& '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'`.
- Documentación: solo estado y pendiente.

## Entregables (todos en `framework/sdr/`)

| Archivo | Rol |
|---|---|
| `Capture-UsbMon.ps1` | Orquestador host (mecanismo **primario** = usbmon). Acciones `check`, `buses`, `text`, `bin`, `probe`, `pull`. adb por ruta completa; salida a `build/usbcap/` (ignorada). |
| `usbmon_parse.py` | Parser/reensamblador PC. Lee **texto usbmon** (`cat …/usbmon/<N>u`) y el **framing binario propio UBC1**; reconstruye BULK OUT/IN por endpoint, salta frames de comando (`--min-len`), y **reporta truncamiento**. CLI `summary`/`reassemble`/`selftest`. |
| `usbmon_cap.c` | Lector binario **on-device** (aarch64, freestanding, raw syscalls). Abre `/dev/usbmonN` (interfaz binaria del kernel, `mon_bin`, `MON_IOCX_GETX`) y escribe UBC1 con **payload completo** (la interfaz de texto topa en 32 B/URB; esta no). Solo lectura del bus. |
| `usb_dump_frida.js` | Respaldo **frida** genérico: engancha una función dada (símbolo/offset/dirección) y vuelca un buffer (ptr+len de los argumentos) a archivos en el dispositivo. No modifica args/tráfico. |
| `Capture-FridaBuffer.ps1` | Lanzador del respaldo frida (compone la config, carga el JS con `frida -U`, `-Pull` baja los volcados). |
| `usbmon_sample.txt` | Muestra sintética de stream usbmon de texto (estilo fastboot) para los tests. |
| `test_usbcap.sh` | Runner host (parser selftest, e2e contra la muestra, validación de argumentos, round-trip UBC1, cross-build aarch64, syntax del JS). |

## Formato de la línea usbmon de texto (lo que se parsea)

`/sys/kernel/debug/usb/usbmon/<N>u` emite una línea por evento, campos separados por espacios:

```
ffff8800aa 438436037 S Bo:2:004:001 -115 1024 = 00112233 44556677 ...
   (1)        (2)     (3)   (4)      (5)  (6)  (8)        (9)
```

1. **URB tag** (hex; casa el submit `S` con su completion `C`).
2. **Timestamp** en microsegundos.
3. **Evento:** `S` submit, `C` callback/complete, `E` error de submit.
4. **Dirección/tipo:** `<tipo><dir>:<bus>:<dev>:<ep>`; tipo `C`=control `Z`=isoc `I`=interrupt
   `B`=bulk; dir `i`=IN (device→host), `o`=OUT (host→device).
5. **Estado** (entero; en `S` suele ser `-115` = `-EINPROGRESS`). En control `S` aquí va `s` +
   5 campos del setup en vez del estado.
6. **Longitud** de datos (solicitada en `S`, real en `C`), decimal.
8. **Data tag:** `=` siguen palabras hex de datos; `<` no capturado; `>` sin datos en este
   evento; `-` error/ninguno.
9. **Datos** en hex, grupos de 4 bytes. **Tope del kernel: 32 B por URB** en la interfaz de
   texto (`DATA_MAX` en `drivers/usb/mon/mon_text.c`).

Los bytes OUT viajan en el evento **S**; los IN en el evento **C**. El reensamblador usa el
evento que realmente lleva datos.

## Estado

- ✅ **Parser (`usbmon_parse.py`)**: modelo de registro común (texto + UBC1), reensamblado por
  `(ep, dir)` en orden temporal, `--min-len` para saltar frames de comando, detección de
  truncamiento (una captura de texto **nunca** entrega una imagen corta en silencio). `selftest`
  host **ALL GREEN** (21 checks).
- ✅ **Lector binario (`usbmon_cap.c`)**: cross-build aarch64 limpio con clang NDK r25c (7176 B).
  Los `_Static_assert` verifican el layout de 64 B del header `mon_bin` (offsets
  busnum@12/ts@16/status@28/len_urb@32/len_cap@36). Escribe UBC1 con payload completo. Modo
  `--probe` para confirmar la decodificación contra el kernel 5.4.123 antes de confiar.
  🟡 **Build-verificado, HW-untested** (no se tocó hardware).
- ✅ **Orquestador (`Capture-UsbMon.ps1`)** y ✅ **lanzador frida (`Capture-FridaBuffer.ps1`)**:
  `Parser OK` (parser de PowerShell, sin ejecutar). adb por ruta completa, salida a carpeta
  ignorada, hashes/tamaños al terminar. 🟡 **HW-untested**.
- ✅ **Respaldo frida (`usb_dump_frida.js`)**: genérico por símbolo/offset/dirección + índices de
  ptr/len; solo lectura de memoria. `node --check` OK. 🟡 **HW-untested** (requiere frida-server
  en las gafas).
- ✅ **Tests host (`test_usbcap.sh`)**: **ALL GREEN** (parser selftest, e2e contra
  `usbmon_sample.txt`, validación de argumentos de la CLI, round-trip UBC1, cross-build aarch64,
  syntax del JS).
- 🟡 **Limitación documentada:** la interfaz usbmon de **texto** topa los datos a 32 B/URB → no
  reconstruye un firmware completo; sirve para ver URBs/direcciones/tamaños/drops y los primeros
  32 B de cada bloque. Para payload completo: `bin` (UBC1) o frida.

## Prueba en gafas para Felipe (pasos numerados; la ejecuta Felipe)

> Preparar el PowerShell: `Set-ExecutionPolicy -Scope Process Bypass -Force`
> y situarse en `<REPO_ROOT>\framework\sdr`. ADB debe estar activo (root por toolya si hace
> falta) y SELinux permissive. adb entra por ruta completa dentro del script.

**A. Compilar el lector binario (una vez, en el PC con WSL/clang NDK):**
1. `bash build.sh` (o el cross-build de `README.md`) deja `usbmon_cap`. Cópialo a
   `framework\sdr\build\usbcap\usbmon_cap` (el script lo busca ahí; o pásalo con `-CapBin`).
   Comprueba: `bash test_usbcap.sh` debe decir **ALL GREEN**.

**B. Comprobar usbmon e identificar el bus del módem (gafas conectadas):**
2. `.\Capture-UsbMon.ps1 check -MountDebugfs`
   → Debe mostrar `usbmon_debugfs=present` (o `debugfs_mounted=ok`) y listar los nodos
   `/dev/usbmon*`. Si no hay usbmon ni se puede montar, usa la vía **frida** (sección E).
3. `.\Capture-UsbMon.ps1 buses`
   → Lista `bus=… dev=… vid:pid`. Localiza la línea marcada `<== MODEM …`:
   `2ca3:0040` (BootROM) o `18d1:d00d` (LK fastboot) durante el arranque del analógico, o
   `2ca3:1020` (chip Sparrow2) para el pipeline propio. Anota el **busnum** (= `-Bus`).
   *Comprueba cada salida: confirma vid:pid y que el busnum es el del módem.*

**C. Captura de texto (ver estructura: URBs/tamaños/drops; primeros 32 B):**
4. `.\Capture-UsbMon.ps1 text -Bus <busnum> -Seconds 25`
   → Al ver `DISPARA AHORA…`, en las gafas **entra al analógico del tercero** (dispara el
   arranque del módem). Guarda `build\usbcap\cap-bus<busnum>-<ts>.usbmon.txt`.
5. `python3 usbmon_parse.py summary build\usbcap\cap-bus<busnum>-<ts>.usbmon.txt`
   → Tabla por endpoint (urbs, bytes, truncados). Identifica el **ep OUT** con mucho tráfico
   (el de la descarga del firmware). *Comprueba: el ep del módem aparece con muchos URBs OUT.*

**D. Captura binaria (payload completo para reensamblar el firmware):**
6. (Opcional) `.\Capture-UsbMon.ps1 probe -Bus <busnum> -ProbeCount 8`
   → Imprime 8 eventos decodificados (bus/dev/ep/len). *Comprueba: los campos son plausibles
   (bus = el tuyo, len_urb razonables); si salen absurdos, no sigas: avisa.*
7. `.\Capture-UsbMon.ps1 bin -Bus <busnum> -Seconds 25 -Ep <ep> -Dir o`
   → Al ver `DISPARA AHORA…`, repite el arranque del analógico. Baja
   `build\usbcap\cap-bus<busnum>-<ts>.ubc` e imprime **tamaño + sha256**.
   *Comprueba: records > 0 y bytes de payload > 0.*
8. `python3 usbmon_parse.py reassemble build\usbcap\cap-bus<busnum>-<ts>.ubc --ep <ep> --dir o --min-len 64 --out build\usbcap\modem_fw.bin`
   → Reconstruye el payload. *Comprueba la salida:* `complete True` y `truncated_urbs 0`
   (si sale `complete False`, la captura quedó corta → vía frida). Verás `captured_bytes`,
   `reported_bytes`, `sha256` y las longitudes de los URB.
9. Compara **en local** `build\usbcap\modem_fw.bin` con el firmware stock de
   `captures/full-dump-20261204-160932/system/vendor/modem_firmware/sparrow2/` (tamaños,
   `IM*H`, % de bytes iguales). **No subas el .bin a git**; a la bitácora solo van tamaño/sha.

**E. Respaldo frida (si usbmon no está en el kernel):**
10. Necesitas `frida` en el PC y `frida-server` aarch64 en las gafas (pásalo con
    `-FridaServer <ruta>` para que el script lo empuje y arranque, o arráncalo tú).
11. `.\Capture-FridaBuffer.ps1 -Process <proc> -Module <lib.so> -Symbol <func> -PtrArg <i> -LenArg <j> -Seconds 30`
    (la función concreta del cargador la decide el frente del objeto sellado).
    → Al ver el aviso, dispara el arranque del analógico.
12. `.\Capture-FridaBuffer.ps1 -Pull` → baja los volcados a `build\usbcap\` (tamaño+sha).
    *Comprueba: hay `dump-*.bin` con longitud > 0; compáralos con el stock como en el paso 9.*

## Pendiente

- Ejecutar la prueba en gafas (Felipe): confirmar usbmon presente, identificar el bus del módem,
  y validar que `usbmon_cap --probe` decodifica bien el header `mon_bin` del kernel 5.4.123.
- Elegir la función concreta del cargador para la vía frida (frente del objeto sellado).

## Commits

| Hash | Asunto |
|---|---|
| `31041b3` | docs(usbcap): abrir bitacora de la herramienta de captura USB |
| `76ccc3d` | feat(usbcap): parser/reassembler usbmon texto + framing binario UBC1 |
| `0838531` | feat(usbcap): lector binario on-device usbmon_cap.c (aarch64, UBC1) |
| `1803b94` | feat(usbcap): respaldo frida generico (hook por simbolo/dir, volcado ptr+len) |
| `1b6f375` | test(usbcap): runner host + muestra usbmon sintetica |
| (este) | docs(usbcap): formato usbmon, estado y procedimiento en gafas |

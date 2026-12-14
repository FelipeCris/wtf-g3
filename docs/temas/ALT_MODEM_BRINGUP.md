# ALT_MODEM_BRINGUP — bringup del módem con las imágenes alternativas (2024-12-11)

> Frente: replicar el flujo del framework de terceros (the third-party framework; fuente de conocimiento interna,
> procedencia marcada) para activar vídeo analógico CVBS con las **4 imágenes alternativas**
> `dsp/l1c/cp/ap` (build DJI 2024-12-11) **sin** nuestro hook del M7, cargando solo en RAM del
> módem (volátil, restaurable al reiniciar). Rama: `research/alt-modem-bringup`.
>
> Contexto previo (no re-derivar): `SEALED_OBJECT_RE.md` §CORRECCIÓN e «Imágenes capturadas e
> identificadas»; `FRIDA_TRACE_ANALOG.md` «Traza 4»; `RE_PLUGIN_ANALOG_VIDEO.md`.
> Imágenes locales **ignoradas**: `captures/thirdparty-modem-imgs-20241211/` (+ `SHA256SUMS`).
> **Nunca** subir firmware/imágenes/binarios al repo.

## Objetivo 1 — RE estático de `the third-party framework-analog-host`

Material (solo lectura):
`captures/full-dump-20261204-160932/.../system/the third-party framework/libexec/the third-party framework-analog-host`
(ELF aarch64, **no stripped**, NDK r25c, sha256 `30f98e16…`) y los `.so` del plugin en
`.../system/the third-party framework/lib/plugins/analog-video/` (`libanalog_video.so`, `libanalog_loader.so`).
Decompilación: Ghidra 12.1.4 headless (`scripts/Invoke-GhidraHeadless.cmd` +
`DecompileFunctions.java`) — REA/Ghidra en Windows no acepta ELF ARM64, así que el host se
decompiló con el harness del proyecto; copia en `framework/sdr/build/re/host_clean.c` (ignorada).
Desensamblado puntual con `llvm-objdump`/`llvm-readelf` del NDK.

### Hallazgo marco (✅): `the third-party framework-analog-host` es un **lanzador fino**

`main` (`@0x106520`) sólo despacha `argv[1]` y delega el trabajo real en el plugin:

- Exige `getuid()==0` y comprueba que `libanalog_video.so` y `libpluginloader.so` sean regulares
  y de modo esperado (lstat); fija RT (`sched_setscheduler` FIFO, `setpriority`, afinidad CPU0-3),
  `prctl(PR_SET_NAME,"the third-party framework-analog")`, `setenv THIRD-PARTY_ANALOG_CORE_HOST=1`.
- `dlopen("/blackbox/system/the third-party framework/lib/libpluginloader.so")` →
  `dlopen(".../analog-video/libanalog_video.so")` y resuelve los **thunks** del motor:
  `av_runtime_describe_v1`, `av_runtime_run_v1`, `av_runtime_role_v1`, `av_runtime_session_v1/_v2`,
  `av_runtime_direct_writer_v1`, `av_runtime_scanout_policy_v1`, `av_runtime_ui_layers_v2/_v3`.
- Cada thunk `av_runtime_*` hace `dlopen` de `libanalog_loader.so` y llama a su `av_protected_*`
  (confirmado en `RE_PLUGIN_ANALOG_VIDEO.md` §3.2). ⇒ **Toda la lógica que toca el módem
  (brload/fastboot/dji_mb_ctrl/upload/tune) vive en el plugin + loader sellado, NO en el host.**

Despacho por `argc`/`argv[1]` (de `main`):

| Invocación | Rama en `main` | Entrada al motor |
|---|---|---|
| `--inspect` | imprime descriptor JSON y sale | `av_runtime_describe_v1` |
| `--recover-only` | preflight de recuperación | `the third-party framework_recovery_preflight` + describe |
| `--serve` | bucle de servicio **en el host** | `the third-party framework_analog_service` → `av_runtime_session_v2` |
| `--reader …` | — | `av_runtime_run_v1(argc-1, argv+1)` |
| `--controller <ses> <MHz> <sc> [memfd:fd]` | rol 1 | `av_runtime_role_v1(1, 5, argv)` |
| `--controller-upload <ses>` | rol 5 (worker, no `dlclose`) | `av_runtime_role_v1(5, argc-1, argv+1)` |
| `<ses> stdin` | rol 2 (proceso de sesión) | `av_runtime_role_v1(2, …)` |
| `--guard <ses>` | rol 3 | `av_runtime_role_v1(3, 4, argv)` + `%s/reader.pid` |
| `--guard-inspect` | rol 4 | `av_runtime_role_v1(4, 2, argv)` |
| `--scanout-guardian` | `the third-party framework_scanout_guardian_main` | (independiente) |

### (a) `--controller-upload <session>` — ✅ parcial / 🟡 bytes

- ✅ **Despacho:** `argc==3`, `argv[2]`=dir de sesión → `av_runtime_role_v1(5,…)` (rol 5). El host
  mantiene el SDK abierto (salta `dlclose` para este modo). El trabajo lo hace
  `libanalog_video.so::av_runtime_upload_v1` → `libanalog_loader.so::av_protected_upload_v1`.
- ✅ **Canal y naturaleza (cadenas en claro de `libanalog_loader.so`, fuera de la región sellada):**
  sube por el canal **`dji_mb_ctrl`** (lock `/tmp/dji_mb_ctrl_%#x.flock`, el `0x9001e07` visto en
  vivo). Registra `CONTROLLER_UPLOAD rc=%d complete=1`, y en error
  `protected controller upload/commit failed` / `protected controller authentication/hash`. ⇒ es un
  **blob autenticado+hasheado que se "commitea" al controlador del módem** tras cargar el firmware.
  El origen de los datos es la carpeta de sesión (el blob del controlador va junto a las `.img`).
- 🟡/❌ **Estructura byte a byte:** se construye dentro de `av_protected_upload_v1` (loader
  **stripped**) y del framing DUML de `dji_mb_ctrl`. **No reconstruible** estáticamente desde el host;
  requiere RE del loader (y parte del objeto sellado). Se sugiere continuar con otro agente
  especialista para los bytes exactos.

### (b) `--controller <session> <MHz> <n> memfd:<fd>` — ✅ contrato / 🟡 modem

- ✅ **Contrato de argumentos (de `main`):** `argv[2]`=dir de sesión; `argv[3]`→
  `setenv THIRD-PARTY_ANALOG_INITIAL_MHZ` (=`5880`, **frecuencia de sintonía en MHz**);
  `argv[4]`→ `setenv THIRD-PARTY_ANALOG_INITIAL_SCALE` (=`36`); con `argc==6`, `argv[5]`=`memfd:<fd>` se
  pasa tal cual (handle de memoria compartida del vídeo; con `argc==5` usa una local). Construye
  `{argv0, session, "/blackbox/system/the third-party framework/libexec/the third-party framework-analog-host", memfd|local, &DAT, 0}` y
  llama `av_runtime_role_v1(1, 5, …)` (rol 1 = controller, `controller.cpp`).
- ✅ **Retune en caliente (protocolo de texto host↔controller):** `send_controller(ctx, str)`
  (`@0x10c490`) escribe líneas de texto sin NUL en el fd `ctx+0x168` (gate: fd≥0 y `ctx+0x41a8==0`).
  El hijo controller las parsea con `sscanf`: `frequency %u`, `frequency %u %c`,
  `frequency-generation %u %s` / `… %32[0-9a-f] %c` (símbolos `av_controller_main`,
  `av_source_set_next_frequency`). El serve también envía `restored 0\n` / `restored 1\n`. El token de
  32 hex lo genera `session_token()` (`@0x10c930`, sembrado por pid) para atar un retune a su sesión.
- ✅ **Rango válido (esquema JSON en `libanalog_video.so`):** `frequency_mhz` **5470–5945**,
  `scale_percent` **100–225** `multipleOf 5`, `minProperties 1`, control oculto.
- 🟡 **`36` NO es `scale_percent`** (su rango es 100–225). `THIRD-PARTY_ANALOG_INITIAL_SCALE=36` queda con
  significado **sin confirmar** (posible unidad/zoom distinto del `scale_percent` del status). `5880` sí
  es MHz (R-band). Los comandos MHz→módem salen por `dji_mb_ctrl` dentro del rol 1 (no en el host).

### (c) Qué pone el Sparrow2 en BootROM antes de `brload` — ✅ primitivas / 🟡 cuál usa

- ✅ `libanalog_loader.so` (cadenas en claro) usa `/system/bin/setprop` + `dji.sdrs_agent_service`,
  `/system/bin/getprop` + `init.svc.dji_sdrs_agent`, `/system/bin/dji_mb_ctrl`, `/system/bin/brload`,
  `/system/bin/fastboot`, **`/sys/class/gpio/gpio0/value`** y **`/dev/.pigeon_bringup_done`**
  (+ `missing pre-recovery bringup witness`). ⇒ el loader **detiene el agente stock**
  (`setprop dji.sdrs_agent_service 0`) y **tiene la primitiva de reset por `gpio0`** y la verificación
  del testigo de bringup, igual que nuestro `s2_ap_bringup`.
- ✅ Único comando de módem observado antes de `brload` (frida, traza 4):
  `dji_mb_ctrl -S test -R diag -g 28 -t 1 -q 115 -s 0x3e -c 1 -o 10000000 00` → es una **lectura diag**
  que vuelca `cp_nvram` a `session/analog-before.bin` (no es el disparador de BootROM).
- 🟡 La traza de `open()` de frida **no** mostró escritura a `gpio0` en este flujo, así que no está
  confirmado si el loader pulsa `gpio0` aquí o se apoya en el reset implícito de `brload` tras parar el
  agente. **Decisión para el script:** el pulso `gpio0` queda como **paso opcional con gate**
  (`-Gpio0Reset`), por defecto desactivado (el tercero no lo mostró), con nota de probar con/sin.

### (d) `--reader --fm-monitor` — ✅

- ✅ `--reader` → `av_runtime_run_v1`; implementado por la clase **`G3AnalogReader`**
  (`libanalog_video.so`): `video(u32 gen, u32, const short* samples, size_t n)` consume **bloques de
  muestras de 16 bits** (FMS1; `code_bits=10` en palabras de 16 bits — concuerda con
  `THIRDPARTY_ANALOG_OBSERVE.md`), más `publish_telemetry(g3_mot1_telemetry,…)`, `admit_live`,
  `source_clock_identity`. Lee **iface 7 / EP 0x88** por bulk en lecturas de **65536 B** con hasta
  **32 URB asíncronos** (`--async-urbs 32`); la variante de vídeo va FIFO 10 / CPU 2.
- ✅ Descriptor (`av_runtime_describe_v1`, comprobado por el host): `abi=1`, tamaño de descriptor
  `0x28`; `the third-party framework_analog_service` valida búfer de muestras `0x784a8` B/bloque (492712) y, para las capas
  UI v3, display `0x780`×`0x438` (1920×1080) con stride `0x800` (2048). `sample_rate`,
  `samples_per_block`, `wire_block_bytes`, `code_bits`, `sample_storage_bits`, `width`, `height` salen
  en el status JSON.
- ✅ `--fm-monitor` = **diagnóstico de cadencia/scanout**, no un camino de datos aparte: imprime
  `{"event":"applied","monotonic_s":…,"reader":%d,"period_us":…,"rc":%d,"policy_protocol":2,"count":%u}`
  y `{"event":"restored",…}` (política de scanout por filas).

### Consecuencia de diseño (✅)

El firmware (brload + 12 fastboot) es **reproducible con herramientas stock de DJI**
(`/system/bin/brload`, `/system/bin/fastboot`) y es la parte novedosa de nuestra variante. Pero
**el handshake post-carga que hace salir CVBS (`--controller-upload` + `--controller` + sus comandos
por `dji_mb_ctrl`) vive en el plugin de terceros** (`libanalog_video.so` → loader sellado) y **no es
reconstruible** desde el host. Por tanto el script (Objetivo 2):
1. replica la **carga de firmware** de las 4 imágenes alternativas (nuestra parte), y
2. para el streaming/tune expone pasos **opcionales con gate** que invocan el **binario de terceros
   ya presente en el dispositivo** (`the third-party framework-analog-host --controller-upload` / `--controller`) con el
   `argv` reconstruido, para poder probar por fases. Sin ese handshake, la lectura de iface 7/EP 0x88
   es **diagnóstica** (mide bytes/s; 🟡 probablemente no haya CVBS continuo sin el controller).

## Objetivo 2 — `framework/sdr/Invoke-AltModemBringup.ps1`

Ver sección "Uso" (abajo) y el script. Fases `preflight|run|read|controller|restore|status|cleanup`.
Siempre restaura (`setprop dji.sdrs_agent_service 1`) en `restore`. Rutas completas de adb. Lector a
prioridad **normal** con `sleep` (un bucle RT congeló las gafas). Reutiliza el lector de iface 7 que
ya existe en `framework/sdr/` (`die-usb/die_probe.c` / `s2_usb_bulk.c`).

## Objetivo 5 — volcar el firmware DESCIFRADO del módem desde RAM (para diff)

> Ampliación autorizada por Felipe (2026-12-10). **No se descifra nada**: el módem descifra en el
> chip (clave TBIE en OTP) y nosotros leemos su **RAM** con el firmware ya en claro. Base técnica:
> `framework/vendor/opendji/findings/sdr/sparrow2-architecture.md` §4.

### Técnica (✅ reutiliza herramienta propia probada)

Se escenifican las 12 imágenes por `die_probe fbflash` sobre la consola LK (la LK descifra cada
imagen en su dirección de carga al "flashearla"), **con el parche volátil no-chain** `mb 0x6110bcc9
0x57` en la tabla `tbb` de la LK, que **impide el salto a ejecutar `ap.img`**. Así las imágenes
quedan **descifradas y quietas en RAM** y se leen con `hexdump` por la consola LK. **No** se dispara
el `fbflash modem-sparrow-dsp` final (que en el bringup normal es el disparador del AP boot).

- ✅ **Herramienta:** `framework/sdr/sparrow2_lk_dump.py` (ya existente, solo lectura, restaura
  `setprop dji.sdrs_agent_service 1` en `finally`). La fase `dump-plain` de
  `Invoke-AltModemBringup.ps1` la orquesta con `--pre-cmd "mb 0x6110bcc9 0x57"`, `--stage` ×12 y
  `--region`.
- ✅ **Dirección del parche `tbb` para G3 — PROCEDENCIA (no inventada):** `0x6110bcc9` es la que
  **nuestro propio** `framework/sdr/s2_ap_bringup.py:665` ya escribe en **G3** (`e3t_zv902`, build
  38460) y que está validada porque el bringup da vídeo. El LK (= `bootarea.img` = `modem-pub`) es
  **stock en ambos flujos** (tercero y nuestro), así que el mismo parche vale para volcar tanto las
  imágenes **alternativas** como las **stock**: solo cambia el payload en `dsp/l1c/cp/ap`, no la LK.
  La N3 retail usaba `0x6110bcc9` también; aquí **no** se reutiliza a ciegas: es la ya usada en G3.
  🟡 El comportamiento "no-chain" para el caso de volcado queda marcado **"verificar en gafas"**
  (nuestro bringup usa ese byte pero luego sí dispara el AP; el volcado NO dispara).
- **Mapa de RAM (regiones que vuelca `dump-plain`):** `ap`=`0x00000400`, `l1c`=`0x71000000`
  (+`l1c_seg1`=`0x73018000`), `cp`=`0x70000000` (+`cp_seg1`=`0x73078000`), `dsp`=`0x73200000`. Las de
  `ap/l1c/cp` están confirmadas por §4 y por las cabeceras alt (`SEALED_OBJECT_RE.md`: cp CP2
  `0x73078000`, l1c L1C2 `0x73018000`, dsp BLLK `0x73200000`). 🟡 **`dsp @0x73200000` por verificar**
  en gafas (puede no ser direccionable desde la vista de la LK; es el bloque **+44 %** y el candidato
  nº1 a contener la cadena FM/CVBS). SCP no es direccionable por `hexdump` de la LK (core aparte).
- **Salida:** `captures/sparrow2-plain-<set>-<ts>/` (ignorado) con los `.bin` + `MANIFEST.txt`
  (sha256+tamaño). **Firmware de DJI: jamás al repo.** Al repo solo el manifiesto/offsets y el diff.
- **Diff:** comparar `sparrow2-plain-alt` vs `sparrow2-plain-stock` región a región (p. ej.
  `cmp`/`radiff2`); el `dsp` es el primer candidato a mostrar la cadena FM/CVBS que el tercero añade.

### Restauración

`sparrow2_lk_dump.py` hace `setprop dji.sdrs_agent_service 1` al salir (try/finally). Garantía total:
**apagar y encender**. Nada se escribe en flash/OTP.

## Uso (pasos para Felipe — prueba en gafas)

> Requisitos: gafas encendidas y por USB; ADB root; SELinux **Permissive**
> (`Test-LoaderOnHardware.ps1 -Phase enable-adb` y `-Phase permissive`); O4 Pro emparejada
> (`pigeon_current_type=za530_pro`). Las 4 imágenes locales en
> `<REPO_ROOT>\captures\thirdparty-modem-imgs-20241211\`. Todo es **volátil**: ante cualquier rareza,
> **apaga y enciende** las gafas (vuelve a stock).

```powershell
Set-ExecutionPolicy -Scope Process Bypass -Force
$alt = '<REPO_ROOT>\framework\sdr\Invoke-AltModemBringup.ps1'
# (para dump-plain hace falta die_probe compilado:)
& '<REPO_ROOT>\framework\sdr\Invoke-AnalogRfG3.ps1' -Phase build   # una vez, en el PC

1) & $alt -Phase preflight                 # solo lectura: valida device/build/za530_pro + sha256
2) & $alt -Phase run -Yes                   # VOLATIL: carga las 4 imagenes alternativas (brload+12 fastboot)
3) & $alt -Phase read -Seconds 6            # mide bytes/s de iface7/EP0x88 (prioridad normal)
4) & $alt -Phase controller                 # imprime el argv del controller del tercero (no ejecuta)
   #   opcional best-effort: & $alt -Phase controller -RunController -Yes
5) & $alt -Phase restore -Yes               # vuelve a 2ca3:1020 (o apaga/enciende)

# Volcado de firmware descifrado (diff):
A) & $alt -Phase dump-plain -ImgSet alt   -Yes   # vuelca RAM con las imagenes 2024-12-11
B) (APAGA Y ENCIENDE las gafas, re-permissive)
C) & $alt -Phase dump-plain -ImgSet stock -Yes   # vuelca RAM con za530_pro stock
D) & $alt -Phase restore -Yes
```

Qué esperar y cómo recuperar:
- `run`: debe terminar en `ALT-LOAD OK`. Si sale `ERR ...` o falla un `fastboot` → **apaga y
  enciende** (el log queda en `framework\sdr\build\logs\altrun-*.log`, ignorado).
- `read`: líneas `t=.. rchar=.. delta=..` y `ALT-READ DONE ... bytes_per_s_avg=..`. Si el módem no
  emite por iface 7 sin el controller del tercero, `delta` será ~0 (dato esperado, 🟡).
- `dump-plain`: barras de progreso por región y los `.bin`+`MANIFEST.txt` en
  `captures\sparrow2-plain-<set>-<ts>\`. Si una región falla (p. ej. `dsp @0x73200000`), ajustar
  tamaños/direcciones y reintentar; marcado como "verificar en gafas".
- Restauración garantizada siempre: **apagar y encender**. SELinux vuelve a Enforcing al reiniciar.

## Pruebas offline (2026-12-10, sin dispositivo)

- ✅ `sh -n framework/sdr/alt_modem_bringup.sh` → `SH-SYNTAX-OK`; sin bytes no-ASCII.
- ✅ Parser de PowerShell 5.1 + AST de `Invoke-AltModemBringup.ps1` → `PS-PARSER-OK` / `PS-AST-OK`.
- ✅ `python -I -m py_compile framework/sdr/sparrow2_lk_dump.py` → `PY-OK`.
- ✅ Decompilación del host con Ghidra headless (harness del proyecto) → `DECOMPILE_OK`
  (`framework/sdr/build/re/host_clean.c`, ignorada).

## Reglas de seguridad aplicadas

- Nada se ejecuta contra las gafas desde esta sesión (solo preparación y documentación).
- **Nunca** OTP ni reflash persistente del Sparrow2; todo carga **solo en RAM** y se restaura
  reiniciando. No se escribe en `/cali` ni `/blackbox`.
- Las 4 imágenes son firmware de DJI: solo local e ignoradas; el repo lleva solo sha256/manifiesto.

## Pendiente

- 🟡 Bytes exactos de `av_protected_upload_v1` y de los comandos `dji_mb_ctrl` de tune (loader
  stripped + sellado): no se pudo; se sugiere continuar con otro agente especialista.
- 🟡 Significado de `THIRD-PARTY_ANALOG_INITIAL_SCALE=36`.
- 🟡 Prueba en gafas (autorización de Felipe): carga de imágenes alternativas, lectura de iface 7 y
  `dump-plain` (verificar `dsp @0x73200000` y el no-chain para volcado).
- 🟡 Diff `sparrow2-plain-alt` vs `-stock` cuando Felipe tenga los volcados (análisis + offsets al
  repo; `.bin` nunca).

## Commits

| Hash | Asunto |
|---|---|
| `705032f` | docs(altmodem): abre bitacora con RE (a)-(d) de the third-party framework-analog-host |
| `025151a` | feat(sdr): alt_modem_bringup.sh -- script de dispositivo del bringup alternativo |
| `4032090` | feat(sdr): Invoke-AltModemBringup.ps1 -- orquestador por fases del bringup alternativo |
| `6d4128d` | docs(altmodem): objetivo 5 (dump-plain), uso para Felipe, pruebas offline |
| `fc8fe0b` | fix(sdr): renombra SECONDS->ADUR (colision con variable especial de mksh) |

## ❌→🟡 1.ª ejecución en gafas de dump-plain -ImgSet alt (2026-12-10 21:42) — bug + hallazgo

Log `captures/sparrow2-plain-alt-20261210-214231/` (ignorado). El volcado **NO** capturó firmware
descifrado alt: la escenificación falló antes.

- ❌ **Bug propio (corregido):** `Invoke-AltModemBringup.ps1:235` ponía la partición `modem-pub`
  (truncada) en vez de `modem-pub_key`. La LK respondió `Not known pname!` ⇒ **la clave pública
  nunca se cargó**. Sin ella, las 4 imágenes seguras (`dsp/l1c/cp/ap`) fallaron la verificación
  (`se_verify_pubkey fail 0xffffffff`, `fail to transfer key`, `checksum verify failed`,
  `Secure image verify failure`). Las no-seguras (`scp/info/amt/pwr/cpnvram/rfnvram/ipc`)
  **sí** cargaron (`Verify success`). Los `.bin` de esa carpeta **no son plaintext válido** (las
  imágenes se rechazaron, no se cargaron a RAM): descartar.
- ✅ **La cadena de arranque funciona** hasta ahí: `brload bootarea.img OK`, LK fastboot sincronizada,
  parche no-chain `mb 0x6110bcc9 0x57` aplicado, 7 de las no-seguras verificadas.
- 🟡 **Pregunta abierta clave:** con `modem-pub_key` corregido, ¿verifican `ap/cp/l1c` (idénticas a
  stock 1300) y **solo el `dsp` (+122 KB) sigue fallando el checksum**? Si es así, confirmaría que
  el `dsp` del tercero NO pasa la verificación stock y que su loader sellado **parchea la LK** para
  saltarse el checksum (ahí vive el secreto). Si verifican todas, el volcado alt saldrá en el reintento.
- ✅ **Sin riesgo:** el secure-boot del módem rechazó lo que no verificó; nada se ejecutó. El volcado de
  `cp_seg1` se cortó a mitad (el módem dejó de responder tras restaurar el agente); se resuelve apagando
  y encendiendo.
- ✅ **Dato lateral:** `l1c` dio `lcs should be production` (life-cycle state del módem) antes del fallo
  de pubkey.


## ✅✅ Volcado en claro del firmware del tercero logrado (2026-12-10 21:58, coordinador al mando)

Tras corregir `modem-pub_key` y los **tamaños de región** (= longitud real del chunk de cada cabecera
IM*H, redondeada a 4 KiB, con el `dsp` primero), el volcado completó sin colgarse. Log
`framework/sdr/build/logs/dump-alt2-*.log`; dumps en `captures/sparrow2-plain-alt-20261210-215628/`
(ignorado, firmware DJI).

**Hallazgo 1 — el bootloader 1600 RECHAZA las 4 imágenes 2024-12-11:**
`flash:modem-pub_key` OK (`SE_PRODUCT_LCS`), scp/info/amt/pwr/cpnvram/rfnvram/ipc = `Verify success`,
pero **`dsp`, `l1c`, `cp` y `ap` → `E:Secure image verify failure`** (en `l1c`, además,
`I:lcs should be production`). Incluso `ap` falla, y su texto plano es idéntico al stock 1300 ⇒ el
rechazo es por **clave/estado de ciclo de vida (LCS) del paquete viejo frente a la LK 1600**, no solo
por el tamaño del `dsp`. ⇒ **El tercero NO carga estas imágenes por la vía stock; su loader sellado
parchea la verificación de la LK** (ahí vive su secreto). `s2_ap_bringup.py` nuestro tampoco las
cargaría tal cual.

**Hallazgo 2 — el módem DESCIFRA en RAM antes de la verificación que falla**, así que el volcado
no-chain capturó **texto plano** pese al `verify failure`:
- `ap.bin` (327 680 B) empieza por una tabla de vectores Cortex-M7 plausible (SP `0x2006e500`,
  reset `0x00003889`) ⇒ firmware real descifrado.
- `dsp.bin` (368 640 B) entropía **5,44**, 24 % ceros (código+tablas, NO cifrado 8,0) — el DSP de
  +122 KB, el objetivo.
- `l1c.bin` 7,08 · `cp.bin` 7,02 · `ap.bin` 7,06 (código con tablas).

⇒ **Tenemos el firmware del tercero en claro para analizarlo offline**, sin su loader sellado y sin la
clave TBIE (el módem descifró). No hace falta ejecutarlo.

**sha256 (texto plano; los .bin NO se suben):**
```
ap.bin       327680  f5bb560a8e6598ab440915efffcfc2e4e817eaf3ca13ac7b80d735f4ec07895b
dsp.bin      368640  22dc92d9bc10a5bdff7b15b8b68fe598a317987c89ad8da9b0329f479d364bd8
l1c.bin      323584  db79227cdf8fc8e3c8c0346f54507f1b0f3b43aee90d153127b288d185230fa0
l1c_seg1.bin 299008  80c5951a96f52512962b104edb8cfb229312dc82ad36620b85437f22290f4489
cp.bin       434176  605f25c28e7abca0f0d79d78beb3c623514daeed06a238e79d9fb6b037a3ff75
cp_seg1.bin   12288  9ad4a2ac3cfab9e10a06c32769715006630fcb7d63c6f820bfe7dca6c854605e
```

**Correcciones de script (commit):** `modem-pub_key` (era `modem-pub`); `$regions` por juego
(`alt`/`stock`) con tamaños reales de chunk y `dsp` primero (antes: genéricos 0x20000/0x80000 →
`cp_seg1` se salía a 0x73080000 y colgaba el volcado antes de llegar al `dsp`).

**Pendiente:** volcar el stock za530_pro (en curso) y hacer diff del DSP; análisis estático del
`dsp.bin` (cadena FM/CVBS). El volcado lo ejecuta el coordinador por ADB con autorización de Felipe.

## ❌ RETRACTACIÓN (2026-12-10 22:05): el volcado "alt" NO era el firmware del tercero

Verificación posterior: los `.bin` del volcado `-ImgSet alt` NO son el firmware 2024-12-11 descifrado.
- `ap.bin` (primeros 300 KB), `cp.bin` (258 KB) y `l1c.bin` del volcado **alt** son **idénticos** a los
  del volcado **stock** (`cmp` byte a byte). Pero las cabeceras IM*H de alt y stock-1600 tienen
  `cksum_plain` **distinto** (`ap` 0x25c39273 vs 0xbc2e9631), así que el plaintext real DEBERÍA diferir.
  Que salgan iguales ⇒ el volcado leyó **contenido residual en RAM** (el stock que corría antes), no el
  firmware del tercero. (El `dsp` difería solo por el estado de ejecución del DSP en esa RAM.)
- Causa: las 4 imágenes del tercero **fallan la verificación** en la LK 1600, y la LK **solo copia la
  imagen a su dirección final tras `Verify success`** (staging buffer `cpy_addr 0x61128050` → destino).
  Con `verify failure`, el destino (0x73200000, 0x400, …) **no se escribe** ⇒ se lee lo viejo. Se
  **invalida** el "Hallazgo 2" anterior (no hay descifrado-antes-de-verificar aprovechable por esta vía).
- ✅ **El volcado `-ImgSet stock` SÍ es válido** (todas `Verify success` → firmware stock-1600
  descifrado real). Sirve de baseline.
- ⇒ Para obtener el firmware del tercero en claro hace falta que la verificación **pase**. Dos vías:
  (D1) replicar el **bypass de verificación** que hace su loader sellado (parche de la LK, de la familia
  del `mb 0x6110bcc9 0x57` que ya usamos para el no-chain) y añadirlo al `--pre-cmd` del volcado; o
  (D2) leer la RAM del módem **mientras su sesión analógica lo tiene cargado** — pero en modo aplicación
  no hay consola LK; habría que ver si `dji_mb_ctrl -R diag` permite lecturas de memoria arbitrarias.

## ✅ Integridad de las 4 imágenes capturadas, probada sin el módem (2026-12-10 22:15)

Pregunta: ¿cómo sabemos que las imágenes del tercero son correctas y están bien copiadas?
- ✅ **Reproducibles:** mismo sha256 en 2 sesiones independientes (20:45 y 21:10).
- ✅ **Son el archivo que él graba:** la traza muestra `fastboot flash modem-sparrow-dsp
  /tmp/g3-analog-the third-party framework/session/dsp.img` — el fichero que copiamos.
- ✅ **Íntegras por su propia firma IM*H:** cada cabecera lleva un SHA-256 del payload cifrado
  (`@0xA0`). Verificado para las 4: `file_size == total` declarado **y** `sha256(payload) ==
  payload_sha` de la cabecera (ap/cp/dsp/l1c = "payload_sha OK (intacta)"). Prueba cerrada, sin módem.
- ⇒ **Consecuencia:** el `checksum verify failed` de la LK 1600 **NO** es por copia corrupta (el
  contenido está íntegro). Es un rechazo genuino de firma/estado (LCS) a imágenes de build 2024-12-11
  por la LK 1600. Queda descartada "copia corrupta" como causa del fallo de verificación.

Método (inline, solo lectura): IM*H v2 offsets total@0x08, hdr@0x10, sig@0x14, payload@0x18,
payload_sha@0xA0; payload = `[hdr+sig : hdr+sig+payload_size]`.

## 🟡 Vía "leer RAM durante el analógico" (dji_mb_ctrl) — evaluada en estático (2026-12-10 22:25)

`dji_mb_ctrl` (`captures/full-dump-20261204-160932/bin/dji_mb_ctrl`, ARM64, stripped) es un **emisor
genérico de comandos DUML**: `-S service -R role -m machine -g type -t idx -s cmd_set -c cmd_id` +
datos (`-1..-8`, long_hex). El tercero usa `-R diag -s 0x3e -c 1 …` (lectura de snapshot cp_nvram).
- 🟡 **No expone un primitivo de "leer memoria" propio.** Podría leer RAM del módem SOLO si el firmware
  del módem en marcha implementa un comando DUML de lectura de memoria (cmd_set/cmd_id concreto). No
  confirmado que exista; hallarlo exige RE del manejador DUML del módem (en firmware cifrado) ⇒ circular.
- ⇒ Vía **incierta**. La vía del bypass de verificación (volcado no-chain con pre-cmd) es preferible:
  se queda en nuestro flujo controlado sin ejecutar el firmware.

## Estado de los 3 frentes paralelos (2026-12-10 22:25)
- **Bypass de verificación de la LK** (cómo el tercero carga las imágenes): subagente en RE estático
  (libanalog_loader.so + LK). Es el frente crítico.
- **Lectura por dji_mb_ctrl durante el analógico**: evaluada → incierta (arriba).
- **Análisis del DSP stock**: EN PAUSA. El volcado stock es válido (baseline), pero el diff útil
  (tercero vs stock) requiere primero el DSP **real** del tercero, que depende del bypass. Analizarlo
  en solitario ahora es prematuro.

## ✅✅✅ Firmware del tercero DESCIFRADO y capturado (coordinador por ADB, 2026-12-10 ~22:56)

Confirmado el bypass end-to-end y obtenido el plaintext real. Ejecutado por el coordinador con
autorización de Felipe (gafas conectadas; todo volátil; restaurado a stock).

- **Candidato A (epílogo `mov r0,r5`→`movs r0,#0`): INSUFICIENTE.** Fuerza "Verify success" pero
  SALTA el descifrado del camino de éxito. Resultado: `ap` 99% idéntico al residual/stock (solo cola
  distinta), `dsp` entropía 1.87 (valores ~0, basura). Log `dump-alt-bypass-20261210-224938`.
- **Candidato #2 (quirúrgico) CORRECTO.** Parchea las dos puertas en su sitio para seguir el camino
  de éxito y ejecutar el descifrado:
  `mb 0x6110b1b9 0xe7` (beq→b, firma siempre OK) + `mb 0x6110b200 0x04` `mb 0x6110b201 0xe0`
  (cbz→b, checksum siempre OK). Resultado (log `dump-alt-bypass2-20261210-225616`,
  `captures/sparrow2-plain-alt-20261210-225616/`):
  - Las 4 (`dsp/l1c/cp/ap`) dan **`Verify success` SIN `failed to auth`** (el bootloader las trata
    como auténticas).
  - `ap`: tabla de vectores M7 válida (SP 0x2006e500), **97.6% distinto del stock** (build real
    diferente), y distinto del volcado del Candidato A.
  - `dsp`: **entropía 6.56** (misma clase que el stock 6.54), no la basura de A.
  - ⇒ Es el **firmware real del tercero descifrado**. 🟡 Alta confianza; no verificable por
    `cksum_plain` (algoritmo del checksum aún no reversado). Validación adicional posible: repetir y
    comprobar reproducibilidad.
- **sha256 del plaintext (local, NO al repo):**
  ```
  ap.bin        a5f8d5d2323588b343bebfd1297f6aef43a659970f101ba6d30aa2a3abf7d7bd
  cp.bin        e8d2a4950ed56d468e74027711276b0d945a569e0a32f3a7613684db47e967e4
  cp_seg1.bin   4e4c3c5baf3bbb0d0df4209df1eee43f188a4763addb54735ebdb6bd70a3474f
  dsp.bin       1455a225a7b042a62c94c7bf95e4d7e5c56a322aa8a89b7a2685be2b12cb1a7a
  l1c.bin       5ed9922d68fc8f411c717baa88492af880cc1a7a00e8b59395e90067ddca7140
  l1c_seg1.bin  a967e80ebf619481862815eae3f17554ab09352e29a14880faf9f0905daf06f6
  ```
- **Diff DSP tercero(2024-12-11) vs stock(1600):** solo 3.8% iguales en el head común — builds
  distintos, diff NO limpio. La cola +112 KB tiene entropía uniforme 6.55 (datos tipo coeficiente).
- 🟡 **Para aislar lo que el tercero AÑADIÓ** hace falta el baseline del MISMO build: el **DSP stock
  2024-12-11** (está en OTA 1300, cifrado). Es volcable descifrado con el mismo método (empujar la
  dsp.img de OTA1300 a altimg + `-VerifyBypass` #2). Entonces: stock-2024-12-11 vs tercero-2024-12-11
  = la modificación pura (y probar la hipótesis "base stock 244800 B + 122 KB añadidos").

## ✅✅ RESUELTO: la modificación del tercero está SOLO en el DSP (2026-12-10 ~23:04)

> ⚠️ **CORRECCIÓN (2026-12-10, reanudación — ver [DSP_ISA_RE](DSP_ISA_RE.md)):** la tabla de abajo
> compara **volcados de RAM** del `dsp` en `0x73200000`, y esos volcados **NO son el DSP descifrado**:
> son el **buffer IQ vivo del RXDFE** (int16 acotado ±1448, 4 cadenas intercaladas, autocorr lag24≈−0.995,
> idéntico en stock y tercero). El "6.8% iguales" es la coincidencia por azar entre dos instantáneas IQ
> independientes, no "código reemplazado" (es uniforme en todos los bloques, 0 bloques >50%). **Lo que SÍ
> es válido:** que `ap/cp/l1c` son stock (por `cksum_plain` del ciphertext) y que el `dsp.img` **cifrado**
> es +122 KB con la modificación en los ~200 KB finales (ciphertext-diff, §"Localización OFFLINE", que
> compara payloads cifrados reales). Pero **el payload descifrado del DSP nunca se observó**; la línea
> siguiente ("ISA desconocida, entropía 6.5 tipo coeficiente") describía el buffer IQ, no código.

Baseline stock-2024-12-11 volcado descifrado (OTA 1300, mismo bypass #2, `-ImgDir
captures/scratch/stock1300 -DspRegion 0x3c000`; dir `captures/sparrow2-plain-alt-20261210-230420`).
Diff vs el firmware del tercero (`...-225616`), ambos build 2024-12-11:

| Imagen | tercero vs stock-2024-12-11 | Veredicto |
|---|---|---|
| `ap`  | 99.4% iguales (10/80 bloques 4K difieren) | = stock (el <1% = RAM de datos de runtime) |
| `cp`  | 100.0% (1/106 bloques) | = stock |
| `l1c` | 99.8% (13/... ) | = stock |
| `dsp` | **6.8% iguales**, +122 KB (244800→367456) | **REEMPLAZADO por versión propia** |

- ✅ **Conclusión:** el tercero toma el perfil stock `za530_pro` **2024-12-11** y **sustituye solo el
  DSP** por uno propio, mucho mayor (+50%): ahí vive la cadena FM/CVBS. `ap/cp/l1c` son stock
  2024-12-11 sin cambios reales.
- ✅ **Por qué el diff byte-exacto no es perfecto:** el volcado lee la RAM del módem DESPUÉS de que
  inicializa (el no-chain no congela del todo los núcleos), así que las zonas de datos/BSS varían ~1%
  entre volcados; el código es estable (de ahí 99-100% en ap/cp/l1c, cuyo texto plano es idéntico por
  `cksum_plain`).
- 🟡 **RE del DSP:** es el blanco, pero es un programa propio **sustancialmente distinto** (no un
  parche pequeño), sin cadenas y de **ISA desconocida** (no ARM; entropía uniforme ~6.5, datos tipo
  coeficiente). No hay una "zona pequeña" que aislar: es casi todo el DSP. Identificar la ISA es el
  siguiente muro (RE abierto).

## ✅✅ Localización OFFLINE de la modificación del DSP (idea de Felipe, 2026-12-10 ~23:20)

**Método (sin gafas, sin descifrar, sin ruido de RAM):** el DSP del tercero y el stock za530_pro
2024-12-11 (OTA 1300) comparten **`wrapped_key` y `module_id` idénticos** (0x30 y 0x40) ⇒ misma
clave/nonce TBIE. Con cifrado de flujo, **ciphertext-diff == plaintext-diff** posición a posición.
Así el diff de los PAYLOADS CIFRADOS revela exactamente qué cambió el tercero, de forma fiable
(a diferencia de los volcados de RAM, que traen ~1% de ruido de runtime).

Cabecera: solo difieren los campos obligados por el payload mayor (total @0x8, payload_size @0x18,
target @0x1c, payload_sha @0xa0). Todo lo demás (clave, módulo, tipo) **copiado del stock**. El payload
cifrado arranca idéntico hasta 0x370.

**Mapa (bloques 4K del payload):**
- Payload `0x00000..0x28000` (~164 KB): **mayormente stock** (57-96% igual; base del DSP con retoques).
- Payload `0x29000..0x3bc40` + **cola +122 KB**: **casi todo nuevo** (0-45% igual). ⇒ **la cadena
  FM/CVBS del tercero vive en los últimos ~200 KB del DSP.**

**Conclusión (idea de Felipe confirmada):** el tercero tomó el DSP stock za530_pro 2024-12-11, conservó
la base (~164 KB) y **reescribió/añadió los ~200 KB finales** (su demod analógico), copiando la
cabecera y la clave del stock (de ahí la "firma copiada" + el bypass de auth necesario).

**Sobre "volcar todos los DSP de todas las OTAs":** el truco ciphertext-diff **solo** vale entre el
tercero y su ORIGEN stock (mismo nonce copiado); otros drones/builds tienen nonce distinto → no son
comparables por cifrado. Fuentes de DSP descifrables que tenemos: OTA 1300 (2024-12-11), OTA 1400 y
dump 1600 (ambos 2026-04-01); 0900/1000 no traen vendor. El RE del DSP sigue requiriendo identificar
la **ISA** (muro abierto); ahora al menos está acotado a los ~200 KB finales.

## ✅ Por qué copian la cabecera: reúso de keystream, NO la firma (idea de Felipe, 2026-12-10 ~23:35)

El tercero conserva la cabecera stock por DOS cosas distintas, solo una de ellas ligada a la verificación:
- **Firma PRAK/checksum:** irrelevante para ellos — se saltan la verificación (bypass). Aquí Felipe
  tiene razón: podían poner cualquier firma.
- **`wrapped_key`/nonce TBIE (CLAVE del cifrado):** ESENCIAL. El payload debe ir cifrado con la clave
  del módem (OTP) o el módem lo descifra a basura; eso no se salta. No tienen la clave ⇒ **reúsan el
  nonce del stock** para reusar el keystream y cifrar su código por XOR (keystream = stock_cifrado XOR
  stock_plano; ambos los pueden obtener como nosotros). Confirmado: TBIE se comporta como cifrado de
  flujo (diff de cifrado posicional, no en cascada); `wrapped_key` idéntica; `ap` cifrado 99.43% igual
  (parche pequeño en ~0x65c) y dsp comparte keystream donde el código coincide.
- ✅ **Implicación:** con stock_cifrado (lo tenemos) + stock_plano (volcable) obtenemos el keystream y
  podríamos **forjar un DSP cifrado válido propio**, cargándolo con el bypass. Único muro restante:
  escribir código de DSP = identificar la **ISA** (abierto).
- 🟡 **Sub-pregunta abierta:** cómo cifran la cola +122 KB (offsets > 244800, sin keystream stock en esa
  zona). Posible reúso/continuación del keystream; no resuelto. Entropía de la cola = 8.00 (bien cifrada).

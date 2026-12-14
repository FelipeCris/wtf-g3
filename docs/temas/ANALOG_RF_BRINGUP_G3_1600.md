# Bitácora: receptor analógico propio en la G3 fw `01.00.1600` (`38460`)

- **Rama:** `worktree-agent-a7ed7cbdd399b1043` (base `main` `53cc13b`)
- **Fecha:** 2026-12-10
- **Alcance:** preparar, sin hardware, la puesta en marcha del receptor de
  `framework/sdr/` en nuestra G3 (fw `01.00.1600`, build `38460`) y su salida en
  pantalla por `analog-compositor` (`mode=plane-punch`). Nada se ejecuta contra
  las gafas: el dueño corre cada paso.
- **Convención:** ✅ confirmado (con ruta) · 🟡 hipótesis/parcial · ❌ descartado.

---

## 1. Estado de partida

- 🟡 La cadena RF (`s2_ap_bringup.py` → hook → `s2_sdr_daemon`) nunca se ha
  ejecutado en nuestra unidad 1600. Pendiente anotado en
  [`OPENDJI_ANALOG_MEJORAS.md`](OPENDJI_ANALOG_MEJORAS.md) («Próximo paso opcional»).
- ✅ La salida en pantalla (`analog-compositor`, `plane-punch`, ARGB) está validada
  en la 2ª G3 fw1600 con placeholder: [`ANALOG_COMPOSITOR_G3.md`](ANALOG_COMPOSITOR_G3.md).

## 2. Inventario: herramientas y supuestos frente a 1600

Evidencia offline de 1600: dump `captures/full-dump-20261204-160932/` (solo
lectura; `system/build.prop:6,25` = build `38460`, `ro.product.device=e3t_zv902`).

| Pieza | Supuesto que hace | ¿Vale para 1600? | Evidencia |
|---|---|---|---|
| `sparrow2_lk_dump.detect_goggles_transport()` | `adb devices -l` lista `product:e3t_zv902` | ✅ | banner `adbd` `ro.product.name=e3t_zv902` en `SESION_GAFAS_20261204.md:254` |
| `s2_ap_bringup.py` / `s2_profile_preflight.py`: perfil MULTI_BIN | `/cali/sdr/nvram/pigeon_current_type` existe y nombra un subdirectorio con `ap.img`+`l1c.img` | ✅ `za530_pro` (en la unidad del dump) · 🟡 en la 2.ª unidad lo dirá el preflight | dump `cali/sdr/nvram/pigeon_current_type`; `SESION_GAFAS_20261204.md:1372` |
| Lista de 12 etapas (`STAGE_SPEC`) | Igual al manifiesto stock | ✅ idéntica, mismo orden y orígenes `root`/`nvram` | dump `etc/s2_fastboot.json` y `etc/dji.json` (`bootctrl.image.fastboot`) |
| Digests de referencia `za530_pro` 38460 | `ap.img` `58b07400…`, `l1c.img` `05563b6c…` | ✅ raíz y `za530_pro/` coinciden byte a byte | `sha256sum` del dump (ver §3) |
| `plain_checksum @0x98` (paridad 1400≡1600) | `ap=0xbc2e9631`, `l1c=0x4e891ef0` | ✅ | `od -j152` sobre el dump; [`OPENDJI_ANALOG_MEJORAS.md`](OPENDJI_ANALOG_MEJORAS.md) Paso 2 |
| Pin de reset del chip de radio | `gpio0`, pulso activo-bajo | ✅ `reset_pin {group 0, port 0, index 0}` | dump `etc/dji.json` (`configuration.reset_pin`) |
| Servicio stock | `dji.sdrs_agent_service` 0/1 para y arranca `dji_sdrs_agent` | ✅ | dump `init.rc:602-611` (`seclabel u:r:dji_services:s0`) |
| IDs USB del arranque | BootROM `2ca3:0040`, LK `18d1:d00d`, bus 1 | ✅ | dump `etc/dji.json` (`bootctrl.usb`) |
| Parche LK `mb 0x6110bcc9 0x57` (+ `0x6110bcca..d1 = 0x06`) | Mismo `tbb` de LK que en 1400 | 🟡 `bootarea.img` se recompila en 1600 (`plain_ck 0xddaf6766`, tamaños de *chunk* iguales). Un tercero usa los mismos offsets en 1600 | [`OPENDJI_ANALOG_MEJORAS.md`](OPENDJI_ANALOG_MEJORAS.md) Paso 2.2; [`ANALG3N_ANALISIS_GEMINI.md:85`](ANALG3N_ANALISIS_GEMINI.md) |
| Hook AP `-DTARGET_G3_1400` (símbolos `0xa625`, `0x6409`…, slot `0x898`) | Mismo `ap.img` en claro que en 1400 | ✅ binario en claro idéntico (`plain_ck`) · 🟡 de qué perfil salieron los símbolos de upstream (su `ap.img` medía `317,344 B`, igual en `za530_pro` y `za530_lite`). La comprobación `dw 0x894` == `0000a625` lo resuelve *fail-closed* antes de cargar el hook | `framework/sdr/s2_ap_hook.c:30-40`; `REA-QWEN/work/ext/OpenDJI/findings/root-and-security/g3-root-and-comparison.md` §2 |
| Parche L1C de la Banda 4 | `dw 0x71047084` contiene `0a8009eb` | 🟡 mismo `l1c.img` en claro; si no coincide, el script **omite** la ampliación (no aborta) y solo queda sintonizable ~5725–5874 MHz | `framework/sdr/s2_ap_bringup.py:625-632` |
| Ventana SHARERAM G3 | `0x73278000`, `0x140000` B | ✅ (hook y daemon usan el mismo valor; el daemon detecta G3 por `/system/build.prop`) | `framework/sdr/s2_shareram.h`; dump `system/build.prop:25` (2053 B < búfer de 16 KiB) |
| Daemon ↔ compositor: `sdr-canvas.bin` | 64 B de cabecera `OSDR` + 640×360 ARGB, `.tmp` + `rename` | ✅ misma estructura en ambos lados | `framework/sdr/s2_sdr_daemon.c:110-125,310-322`; `framework/mods/mods/analog-compositor/analog_compositor_core.h:21-55` |
| Daemon ↔ compositor: `analog-on` | El compositor ignora un `analog-on` previo a su arranque; vale cuando el daemon lo recrea | ✅ el daemon lo crea con `O_TRUNC` al leer `analog`/`open` en `menu.cmd` | `s2_sdr_daemon.c:1356-1366`; `analog_compositor_core.h:303-323` |
| Canales sintonizables | `mhz_to_nf`: 5130–5249 y 5470–5969 MHz | ✅ A, B, E, F, R completas · ❌ L/D/U/X fuera de rango (el daemon ignora la orden) | `s2_sdr_daemon.c:245-268` |
| `die_probe` en las gafas | `/data/local/tmp/die_probe` ya presente | ❌ **ningún script del flujo lo sube** (`s2_ap_bringup.py` y `wtfg3_analog_start.sh` lo asumen; solo `die-usb/push_probe.sh`, en bash) | `s2_ap_bringup.py:554`; `die-usb/push_probe.sh` |
| `wtfg3_analog_start.sh` | bash; sube los mods N3 (`display_hook`, `menu_inject`, `analog_menu`, `sdr_view`) y crea `menu-inject-on` | ❌ no aplica a nuestra G3 (la salida es `analog-compositor` vía loader) y no corre en PowerShell | `framework/sdr/wtfg3_analog_start.sh:110-130` |
| `adb` en scripts Python | `adb` en el `PATH`; `s2_profile_preflight.py --adb` pasa por `shlex.split` | 🟡 en Windows hay que anteponer `env\platform-tools\platform-tools` al `PATH`; una ruta con `\` en `--adb` se rompe con `shlex` (usar `/` o el `PATH`) | `sparrow2_lk_dump.py:36-41`; `s2_profile_preflight.py:155` |
| SELinux | `su` escribe `/data/local/tmp/wtfg3`, `setprop dji.*`, `gpio0`, `/dev/ttyS1`, `/dev/bus/usb` | 🟡 con Enforcing `su` no puede ni leer `/data/local/tmp` → se exige **Permissive** de sesión (como el harness) | `framework/install/Test-LoaderOnHardware.ps1:10-19` |
| Consola LK desde Windows | `adb shell` con stdin por tubería (`LkConsole`) | 🟡 upstream declara soporte Windows; no probado por nosotros | `sparrow2_lk_dump.py:114-133`; `REA-QWEN/work/ext/OpenDJI/findings/FINDINGS_LOG.md:12` |

### Discrepancias y resolución

1. ❌→✅ `die_probe` no se sube: lo sube la fase `deploy` del script nuevo
   `framework/sdr/Invoke-AnalogRfG3.ps1` (§5).
2. ❌→✅ `wtfg3_analog_start.sh` es bash y orientado a N3: el script nuevo cubre
   preflight, despliegue, bringup, daemon, sintonía, estado y parada solo para G3,
   sin tocar `wtfg3_analog_start.sh` (ruta N3 intacta).
3. 🟡 `adb` en el `PATH`: el script nuevo antepone la carpeta de
   `platform-tools` al `PATH` del proceso antes de invocar Python.
4. 🟡 Parche LK y símbolos del hook: no se pueden comprobar sin las gafas
   (`bootarea.img` y `ap.img` van cifrados). Quedan como **puntos de parada**
   (`Unexpected word at 0x898`, `brload failed`, sin `]`) en §7.
5. 🟡 SELinux: el procedimiento pone Permissive con el harness antes de tocar
   nada y vuelve a hacerlo tras cada reinicio.

## 3. Hallazgos (se actualiza en cada paso)

- ✅ **Firmware de radio de 1600 en el dump coincide con lo que espera el
  código.** `sha256` (16 primeros dígitos) y `plain_checksum @0x98`:
  `ap.img` raíz y `za530_pro/` = `58b074006d34cfe9`, `0xbc2e9631`;
  `l1c.img` raíz y `za530_pro/` = `05563b6cd1182ba8`, `0x4e891ef0`;
  `za530_lite/ap.img` = `499e998e3620daef`, `0xc529992d`;
  `bootarea.img` (cabecera en `0x400`) `plain_ck = 0xddaf6766`. La raíz es
  copia de `za530_pro/` (también `pwr.bin`, `e23b9980a5d4d701`).
- ✅ **Selftests Python:** `s2_ap_bringup.py --selftest` → `PASS (7/7 cases)`
  antes del cambio y `PASS (8/8 cases)` después (§5), en Windows Python 3.12 y
  WSL Python 3; `s2_profile_preflight.py --selftest` → `PASS`.
- ❌ **Descartado: fallo de enlace de `test_s2_mrc` en `build.sh`.** Un primer
  intento dio `undefined reference to 'log10'`, pero venía de mi script de
  pruebas (sin `-lm`); `framework/sdr/build.sh:62` ya pasa `-lm`. Con `-lm`:
  `35 checks, 0 failures`. Sin cambios en `build.sh`.
- 🟡 **AUTO en G3 usa una ruta sin validar en hardware.** Con `cur_ant == 0`
  el daemon pide al hook una captura de par coherente (`IQ_FLAG_MRC_PAIR`,
  `s2_sdr_daemon.c:1467-1478`; `s2_ap_hook.c:806`) y combina por MRC. Lo
  validado por upstream en G3 1400 son capturas con `ant=0x04/0x0c`
  (`framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md:89-90`);
  `s2_diversity.h` mantiene `TODO(hw-verify)`. Decisión: la primera
  sintonía se hace con `set-antenna 1` (ANT2, máscara `0x04`) y AUTO queda
  como segunda prueba (parámetro `-Antenna` del script).
- 🟡 **Expectativa de imagen en G3:** la ventana SHARERAM de G3 limita cada
  captura a `0x140000` B = 10.67 ms a 15.36 MSPS (`s2_shareram.h`), menos que
  un campo NTSC (≈16.7 ms) o PAL (20 ms), y el escaneo O4 en reposo silencia
  la RX ~60 ms de cada ~111 ms (`s2_ap_hook.c:621`). Es de esperar imagen
  parcial y pocos fotogramas por segundo; el objetivo de la primera prueba
  es enganche (`hsync`, `cvbs`) e imagen reconocible, no vídeo fluido.
- ✅ **Mientras no hay enganche, el canvas no es el placeholder:** sin `cvbs`
  el daemon dibuja espectro y cascada en `sdr-canvas.bin` (`s2_sdr_daemon.c:1520-1543`),
  que el compositor muestra como canvas fresco. El placeholder del compositor
  solo indica que el canvas tiene más de 3 s (`stale_ms=3000`) o no existe.

## 4. Compilación y pruebas host (cifras reales, 2026-12-10)

### Toolchains disponibles

- ✅ NDK r25c: `clang 14.0.7` (`Android (9352603, based on r450784d1)`), con
  `ld.lld`, `llvm-objcopy`, `llvm-nm`, `llvm-readelf`.
- ✅ WSL Ubuntu: `gcc 15.2.0`, `aarch64-linux-gnu-gcc`, `qemu-aarch64`, `python3`.
- ❌ **`arm-none-eabi-gcc` no está** (ni en Windows/MSYS2 ni en WSL). Es el
  compilador de referencia de `build.sh` para el hook Cortex-M7. Cómo
  obtenerlo: `wsl -d Ubuntu -- sudo apt-get install -y gcc-arm-none-eabi
  binutils-arm-none-eabi` (pide la contraseña de WSL), o el paquete «Arm GNU
  Toolchain» (`arm-none-eabi`) para Windows. No se instaló nada.

### Binarios aarch64 de las gafas (NDK clang, `--target=aarch64-linux-gnu`, flags de `build.sh`)

Salida en `framework/sdr/build/` (ignorada por git). Todos: ELF64 AArch64
`EXEC` estático, sin `INTERP`, 0 símbolos indefinidos (`llvm-nm -u`), `LOAD`
con alineación `0x1000` (requisito del cargador del kernel E3T).

| Binario | Tamaño | sha256 (16) | Comprobación con `qemu-aarch64` (WSL) |
|---|---|---|---|
| `s2_sdr_daemon` (`-O3`, + `s2_mrc.c s2_usb_bulk.c fm_cvbs_demod.c`) | 132,640 B | `125bc9ef34255aac` | `--help` imprime el uso (rc 0); `--scan-once common` sin chip → `ERROR: Sparrow2 2ca3:1020 usb0bulk10 not available` (rc 1, falla cerrado) |
| `s2_usb3_ctl` | 21,872 B | `34559f2c20d64c3b` | sin argumentos imprime el uso (rc 2); `ping` sin chip → `ERROR: open /sys/bus/usb/devices` (rc 1) |
| `die_probe` (`die-usb/`) | 25,920 B | `f9edea31cbb56558` | imprime el uso (rc 1); 1 aviso `unused function 'outhex'` |
| `dji_vop_probe` | 39,312 B | `54c991276aca20e8` | no usado en este procedimiento |

El tamaño del daemon coincide con el registrado en
[`DAEMON_LIBM_NEON.md`](DAEMON_LIBM_NEON.md) §4.1 (`132,640 B`).

### Hook Cortex-M7 (NDK clang + `ld.lld`, `--target=armv7em-none-eabi -mcpu=cortex-m7 -mthumb -mfloat-abi=soft -Os -ffreestanding -fno-builtin -nostdlib -T s2_ap_hook.ld`)

| Binario | `.bin` | `wtfg3_omc_hook` | `.text` | `.bss` | Indefinidos |
|---|---|---|---|---|---|
| `s2_ap_hook_g3_clang` (`-DTARGET_G3_1400`) | 5,103 B | `0x00051000` | `0x13ef` B en ITCM (límite 24 KiB) | `0x61180000..0x61191004` (límite 256 KiB) | 0 |
| `s2_ap_hook_clang` (N3) | 5,033 B | `0x00051000` | `0x13a9` B | igual | 0 |

- ✅ **El borrador «v2» del 7 de diciembre ya se compiló con este mismo
  clang**, no con `arm-none-eabi-gcc`: su `.o` lleva `.comment` = `Android
  (9352603, based on r450784d1) clang version 14.0.7`, y nuestro `.bin` N3 es
  idéntico byte a byte al suyo (`sha256 e8435da2f166cbe9…`,
  `REA-QWEN/work/opendji-analog-v2-drafts/s2_ap_hook_v2.bin`).
- 🟡 **Ningún hook compilado con clang ha corrido en un chip.** Upstream
  validó en G3 1400 hooks de `arm-none-eabi-gcc` (`build.sh`). Recomendación:
  compilar el de referencia con `arm-none-eabi-gcc` y usar el de clang solo
  si el dueño acepta el riesgo (es RAM volátil: un fallo se recupera apagando
  y encendiendo).

### Mods de salida (NDK r25c, `aarch64-linux-android28-clang`)

- ✅ `mod_analog_compositor.so` 54,432 B (`aed98f6aa57a1c9e`) y
  `mod_analog_source.so` 30,528 B (`6434e1ddc9054dd8`); única exportación
  `wtfg3_mod_entry` en ambos.

### Pruebas host (WSL Ubuntu, gcc 15.2.0)

| Prueba | Resultado |
|---|---|
| `test_s2_shareram` G3 (`-DTARGET_G3_1400`) | 43 checks, 0 failures |
| `test_s2_shareram` N3 | 43 checks, 0 failures |
| `test_s2_diversity` | 191 checks, 0 failures |
| `test_s2_mrc` (con `-lm`) | 35 checks, 0 failures |
| `test_s2_vid_mode` | 40 checks, 0 failures |
| `test_fm_cvbs` | ALL PASS — TEST1 NTSC 25 dB: PSNR 25.15 dB, 3.09 ms/campo (324.1 fps); TEST2 10 dB: 22.20 dB; TEST3 7.68 MSPS: 24.15 dB, 578.8 fps |
| `test_dji_vop_display` (ruta N3) | **185 checks, 0 failures** |
| `test_analog_compositor` (ASan+UBSan) | 632 checks, 0 failures |
| `s2_ap_bringup.py --selftest` | PASS (7/7) |
| `s2_profile_preflight.py --selftest` | PASS |

## 5. Cambios de código (acotados a G3; ruta N3 idéntica)

| Archivo | Cambio | Ruta N3 / por defecto |
|---|---|---|
| `framework/sdr/s2_ap_bringup.py` | `--hook-bin` y `--usb3-ctl` opcionales (`resolve_local_artifacts`) para empujar binarios de `framework/sdr/build/` | Sin argumentos devuelve las rutas históricas (`sdr/s2_ap_hook.bin`, `sdr/s2_ap_hook_g3.bin`, `sdr/s2_usb3_ctl`); caso 8 del selftest lo comprueba |
| `framework/sdr/Invoke-AnalogRfG3.ps1` (nuevo) | Procedimiento por fases para Windows PowerShell 5.1; solo actúa si `ro.product.device=e3t_zv902` y build `38460` | No toca `wtfg3_analog_start.sh` ni ningún `.c` |

No se modificó código C: `test_dji_vop_display` sigue en 185/0 y el resto de
pruebas de §4 no cambian. Verificación del script sin gafas: el parser de
PowerShell 5.1 no da errores; la fase `build` reproduce los hashes de §4
(`-HookToolchain clang`) y, sin `arm-none-eabi-gcc`, se detiene con
`FALTA arm-none-eabi-gcc: sudo apt-get install -y gcc-arm-none-eabi binutils-arm-none-eabi`;
los 8 scripts que sube a las gafas pasan `dash -n`.

## 6. Procedimiento en las gafas (PowerShell como administrador)

Convenciones: **Estado** = qué cambia en las gafas; **Revertir** = cómo
deshacerlo; **Esperado** = salida que permite seguir. Cualquier salida de §7
es un punto de parada. **La vuelta a stock garantizada es apagar y encender
las gafas**: el hook y la banda ampliada viven en la RAM del chip de radio. El
reinicio es físico (`adb reboot` no funciona).

Variables de la consola (rutas absolutas; la consola de administrador abre en
`C:\WINDOWS\system32`). Hasta que el coordinador integre esta rama, `$rf`
apunta al worktree de la rama:

```powershell
$test = '<REPO_ROOT>\framework\install\Test-LoaderOnHardware.ps1'
$rf   = '<REPO_ROOT>\framework\sdr\Invoke-AnalogRfG3.ps1'
$adb  = '<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe'
```

### Etapa 0 — Preparación en el PC (sin gafas)

0.1. *(Recomendado)* Compilador de referencia del hook:
`wsl -d Ubuntu -- sudo apt-get install -y gcc-arm-none-eabi binutils-arm-none-eabi`.
Estado: ninguno en las gafas. Esperado: termina sin error.

0.2. `& $rf -Phase build` (o `-HookToolchain clang` si se acepta un hook de
clang aún no probado en un chip). Estado: ninguno; escribe en
`framework\sdr\build\`. Esperado: cuatro líneas con tamaño y `sha256` y
`build OK (wtfg3_omc_hook=0x00051000, 0 simbolos indefinidos)`. Los aarch64 deben
coincidir con §4 (`s2_sdr_daemon 132640 B 125bc9ef34255aac`).

0.3. Si el compositor no está instalado en las gafas: compilar los mods
(`NDK_CC=…/aarch64-linux-android28-clang.cmd sh framework/mods/mods/analog-compositor/build.sh`
y lo mismo con `analog-source`) e instalar con el harness **antes** de todo lo
demás, porque necesita un reinicio y el reinicio deshace la etapa (b):

```powershell
& $test -Phase preboot -Mods '<REPO_ROOT>\framework\mods\build\mod_analog_compositor.so','<REPO_ROOT>\framework\mods\build\mod_analog_source.so' -Flags 'analog-compositor-on','analog-source-on'
# reinicio FISICO; la UI debe arrancar normal
```

Estado: loader + mods en `/vendor` (persistente). Revertir:
`& $test -Phase revert` y reinicio. Esperado: `install OK` y, tras el
reinicio, UI stock normal (comportamiento validado en
[`ANALOG_COMPOSITOR_G3.md`](ANALOG_COMPOSITOR_G3.md), Paso 9).

### Etapa (a) — Comprobación de solo lectura

a1. `& $test -Phase enable-adb`. Estado: driver WinUSB en el PC y ADB de
sesión en las gafas. Revertir: reinicio. Esperado: `adb: List of devices
attached … device`.

a2. `& $test -Phase permissive`. Estado: SELinux Permissive **de sesión**.
Revertir: reinicio. Esperado: `SELinux = Permissive OK`.

a3. `& $rf -Phase preflight`. Estado: **ninguno** (solo lecturas; log en
`framework\sdr\build\logs\preflight-*.log`). Esperado:

```text
[rfg3] device=e3t_zv902 build=38460 selinux=Permissive
   dji.sdrs_agent_service = 1
   init.svc.dji_sdrs_agent = running
   pigeon_current_type    = za530_pro
   /dev/.pigeon_bringup_done: /dev/.pigeon_bringup_done
   gpio0: … /sys/class/gpio/gpio0/value  out  1
     2-1 2ca3:1020 speed=5000M
   device=e3t_zv902 build=38460 profile=za530_pro
   ready_for_takeover: True
   [*] Preflight: product=e3t_zv902 build=38460 pigeon_current_type=za530_pro -> stage_dir=/vendor/modem_firmware/sparrow2/za530_pro
   [*] Digests:   ap.img=58b074006d34cfe9 (plain_ck=0xbc2e9631) l1c.img=05563b6cd1182ba8 (plain_ck=0x4e891ef0)
   stage modem-pub_key … (12 líneas stage)
```

Sin líneas `WARN`/`[WARN]`/`[ERR]`. El nombre del bus (`2-1`) y la dirección
de `gpio0` pueden variar; lo que importa es `2ca3:1020` a `5000M` y que
`gpio0/value` exista.

### Etapa (b) — Puesta en marcha temporal del receptor y del daemon

b1. `& $rf -Phase deploy`. Estado: tres binarios inertes en `/data/local/tmp`
(`die_probe`, `s2_usb3_ctl`, `s2_sdr_daemon`). Revertir: `-Phase cleanup`.
Esperado: tres líneas `… OK (sha256 <16 hex>)` iguales a los de la etapa 0.2.

b2. `& $rf -Phase bringup -Yes`. Estado: **volátil**: para el servicio
stock, resetea el chip de radio, prepara las 12 imágenes stock por LK, carga
el hook en `0x51000`, amplía la Banda 4 y rearranca el servicio stock. El
enlace digital O4 queda inutilizable. Revertir: **apagar y encender** (o
`-Phase restore -Yes`). Duración: decenas de segundos. Esperado, en orden
(log en `framework\sdr\build\logs\bringup-*.log`):

```text
[*] Preflight: product=e3t_zv902 build=38460 pigeon_current_type=za530_pro -> stage_dir=/vendor/modem_firmware/sparrow2/za530_pro
[*] Target Goggles 3 (e3t_zv902, fw 01.00.1400) detected at adb transport N   (etiqueta histórica)
[*] s2_ap_hook_g3.bin: ~5100 B -> 0x00051000 (copy 0x2000 B)
[*] Stopping dji_sdrs_agent and pulsing gpio0 reset...
[*] BootROM 2ca3:0040 at /dev/bus/usb/001/NNN; running brload...
brload OK
[*] Sparrow2 LK fastboot 18d1:d00d at /dev/bus/usb/001/NNN
[+] LK console ']' synced
[+] All 12 stock Sparrow2 images staged from /vendor/modem_firmware/sparrow2/za530_pro
[*] Pre-patch 0x894: … 0000a625 …
[*] Hook @ 0x51000: …
[+] L1C Band 4 expanded to full 5470.5..5969.5 MHz (NF 0x08ec..0x0adf)
[*] Triggering LK stock AP boot (0x6110bcd4) via fbflash modem-sparrow-dsp (…)...
[+] Hooked AP enumerated 2ca3:1020 at /sys/bus/usb/devices/2-1 (speed=5000 Mbps)!
[*] Starting dji.sdrs_agent_service=1 (stock 5.8 GHz RFIC/RXDFE bringup)...
[+++] POST-SDRS_AGENT USB 3.0 PING OK: PONG tick=… dump_id=0x… …
[rfg3] bringup OK: hook vivo y servicio stock reactivado.
```

b3. `& $rf -Phase ping`. Estado: ninguno. Esperado: `PONG tick=…` (en G3
1400 upstream registró `dump_id=0xc4670000`, `rxdfetop/rfc_id=0xc4680000`;
valores distintos no son por sí mismos un fallo; `tick` debe crecer entre
dos `ping`).

b4. `& $rf -Phase start`. Estado: proceso `s2_sdr_daemon` y archivos IPC en
`/data/local/tmp/wtfg3`. Revertir: `-Phase stop`. Esperado:
`s2_sdr_daemon v2 online (Sparrow2 USB3 5GHz SDR <-> WTF-G3 analog-menu)`,
`pid=<n>` y `analog.status` con `link=0`, `signal_db=-105`,
`die=Sparrow2-USB3-5G`.

b5. *(Opcional)* `& $rf -Phase scan`. Estado: el receptor barre 47 canales
(solo recepción). Esperado tras ~8 s: `scan_mask=…` y la tabla
`scan-results.txt` con dBm por canal; con un VTX encendido, su canal debe
destacar sobre el suelo de ruido.

### Etapa (c) — Sintonizar el canal del VTX

c1. Preparar el dron **en banco**: antena puesta en el VTX antes de
alimentarlo, potencia mínima (25 mW o «pit mode» si existe), a más de 1 m de
las gafas y en un canal de las bandas A/B/E/F/R. Referencia Raceband:
R1 5658, R2 5695, R3 5732, R4 5769, R5 5806, R6 5843, R7 5880, R8 5917 MHz.
Fuera de 5130–5249 y 5470–5969 MHz el daemon ignora la orden y el script la
rechaza.

c2. `& $rf -Phase tune -Freq 5806 -Band R -Ch 5 -Antenna 1` (ajustar al canal
real). Estado: el daemon pasa a modo analógico (`set-antenna 1`,
`set-mode analog …`), captura y escribe `sdr-canvas.bin`. Revertir:
`-Phase digital` o `-Phase stop`. Esperado a los 3 s: `analog.status` con
`link=1`, `signal_db` claramente por encima de −84 (cerca del VTX, del orden
de −40 a −60 dBm), `frames` creciendo y `sdr-canvas.bin` con `mtime` igual a
`now`. `sdr-daemon.log` no debe mostrar errores.

c3. *(Segunda prueba)* repetir con `-Antenna 0` (AUTO, captura de par MRC en
G3, sin validar en hardware) y comparar `signal_db`/`frames`.

### Etapa (d) — Ver el vídeo con `analog-compositor` (`mode=plane-punch`)

d1. `& $rf -Phase show`. Estado: escribe
`analog-compositor.conf` = `mode=plane-punch` + `fmt=argb` (la combinación
validada) y publica `analog` en `menu.cmd`; el daemon crea `analog-on`.
Revertir: `-Phase hide`. Alternativa con el mod `analog-source`: Status →
Switch → «WTF-G3 Analog» → Confirm. Esperado en la consola: `analog-on` listado
y, en `analog-compositor.log`, `analog-on: present`,
`plane: acquired VIDEO0 fmt=ARGB8888 … order=0 …`, `punch: open GRAPH0 hole`
y `view: off -> canvas`. En las gafas: el canvas ocupa toda la pantalla como
fondo y la UI DJI queda encima; con enganche, imagen del VTX (parcial, ver
§3); sin enganche, espectro y cascada.

d2. `& $rf -Phase status` cuando se quiera: USB, servicio stock, daemon,
`analog.status`, edad del canvas y líneas `view:/stats:` del compositor.
Mantener `analog-on` ≥ 11 s para que aparezca `stats:`.

d3. `& $rf -Phase hide`. Estado: publica `close`; el daemon borra
`analog-on`. Esperado: `analog-on retirado`, `plane: released …` y
`punch: background restored …`; el fondo stock vuelve.

### Etapa (e) — Volver a stock

e1. `& $rf -Phase stop`. Estado: `close`, `set-mode digital`
(`CMD_RESTORE_DIGITAL`), fin del daemon, borra `analog-on` y el canvas.
Esperado: `daemon parado`.

e2. **Apagar y encender las gafas.** Estado: borra la RAM del chip de radio,
Permissive y la sesión ADB. *(Alternativa blanda sin reinicio:
`& $rf -Phase restore -Yes`, esperado `RESTORED 2-1 speed=5000M`.)*

e3. Tras el reinicio: `& $test -Phase enable-adb`, `& $test -Phase permissive`,
`& $rf -Phase cleanup` y `& $rf -Phase preflight`. Esperado: el mismo
preflight limpio de la etapa (a) (`2ca3:1020`, servicio `running`) y nada de
`die_probe`/`s2_*` en `/data/local/tmp`. Comprobar que el enlace digital con
un equipo DJI vuelve a funcionar si se dispone de uno.

e4. *(Solo si se quiere quitar también el compositor)* `& $test -Phase revert`
y reinicio físico.

### Ejecución — Etapa 0.2 (10 de diciembre, coordinador, PC)

✅ `Invoke-AnalogRfG3.ps1 -Phase build` con `arm-none-eabi-gcc 14.2.1` (WSL, instalado por el dueño): `die_probe 25920 B f9edea31cbb56558`, `s2_usb3_ctl 21872 B 34559f2c20d64c3b`, `s2_sdr_daemon 132640 B 125bc9ef34255aac` (iguales a §4) y **`s2_ap_hook_g3.bin 4031 B 7f10c98b30bfb565`**; `build OK (wtfg3_omc_hook=0x00051000, 0 simbolos indefinidos)`. Avisos de compilación solo `-Wunused-function` y `-Wmisleading-indentation` (dos sentencias en una línea, semántica correcta). Mods para la etapa 0.3 recompilados: `mod_analog_compositor.so` 55 512 B (NV12 en plane-punch), `mod_analog_source.so` 30 528 B.

### Etapa (a) en la 2.a G3 (10 de diciembre) -- PARADA por perfil distinto

Tras revert + preboot (compositor + analog-source) + reinicio fisico + enable-adb + permissive, `Invoke-AnalogRfG3.ps1 -Phase preflight` (solo lectura; log preflight-20261210-051531.log):

- OK: device=e3t_zv902 build=38460 selinux=Permissive, uid=0, dji.sdrs_agent_service=1, init.svc.dji_sdrs_agent=running, pigeon_bringup_done, gpio0/value out 1, ttyS1, USB del chip 2-1 2ca3:1020 speed=5000M, ready_for_takeover: True, sin WARN/ERR.
- PARADA: pigeon_current_type = wa140 (no za530_pro). stage_dir .../sparrow2/wa140, ap.img=e92c15391b62adbc (plain_ck=0xef2b9bdf), l1c.img=efa4c472ec3a1385 (plain_ck=0x2c35e983). No se ejecuto deploy ni bringup (punto de parada de la seccion 7).
- Hipotesis: el perfil depende del emparejamiento de la unidad. El volcado de la 1.a unidad (cali/sdr/nvram/pigeon_current_type = za530_pro) incluye tambien cali/sdr/nvram/nvram_wa140/; vendor/modem_firmware/sparrow2/ trae 14 perfiles (wa020, wa030, wa140, wa233, wa520, wa521, wa530, wm1695, za530_lite, za530_pro, universal...).
- Pendiente: analisis estatico del perfil wa140 sobre el volcado y decidir la via (adaptar al perfil de esta unidad / seleccion de perfil / reemparejar) antes de encender la radio.

- RESUELTO (10 dic): `pigeon_current_type` NO es fijo de la unidad; refleja el dron emparejado/en recepcion en ese momento. Con un Mavic Mini 4 Pro emparejado -> `wa140`; al volver al emparejamiento por defecto -> `za530_pro` (ap.img=58b074006d34cfe9, el que espera el procedimiento). Las dos G3 son identicas por dentro. Implicacion: antes de `bringup` hay que confirmar `pigeon_current_type=za530_pro` (perfil para el que el hook esta compilado/verificado); un reemparejamiento o reinicio puede cambiarlo.

- VTX de prueba del dueno: Raceband R7 = 5880 MHz (para la etapa (c) tune `-Freq 5880 -Band R -Ch 7`, cuando se resuelva el perfil).

### Mapa perfil Sparrow2 <-> dron emparejado (2.a G3 fw1600, 10 dic, preflight solo lectura)

El dueno cambio el emparejamiento y leyo `pigeon_current_type` para cada dron. Confirma que el
perfil lo fija el dron, no la unidad. `ap.img` por su sha256 (16) y plain_checksum:

| Dron | perfil | ap.img (sha16) | plain_ck |
| --- | --- | --- | --- |
| O4 Pro (air unit; perfil para bringup) | za530_pro | 58b074006d34cfe9 | 0xbc2e9631 |
| Mavic Mini 4 Pro | wa140 | e92c15391b62adbc | 0xef2b9bdf |
| DJI O3 | wm1695 | 10d395df5e0abeb1 | 0x18dff98b |
| O4 lite | za530_lite | 499e998e3620daef | 0xc529992d |
| Neo 2 | wa020 | b7fae0fbbfcb9992 | 0xeb6033aa |
| Avata 360 | wa530 | fde7e39be2ce1be3 | 0x0367dd1c |
| Avata 2 | wa520 | 385aea2e021629d4 | 0x97e878ca |
| Avata 1 | wa520 | 385aea2e021629d4 | 0x97e878ca |

Notas: Avata 1 y Avata 2 comparten `wa520` (mismo ap.img). `za530_lite` comparte tamanos de
archivo con `za530_pro` pero distinto sha256; el preflight avisa (WARN) y el bringup verifica
los offsets del hook fail-closed en LK (`expected_omc`). **Para `bringup` el procedimiento
exige `za530_pro`** (perfil para el que el hook esta compilado/verificado); volver a ese
emparejamiento antes de encender la radio. Material util para soporte multi-perfil futuro.

### Etapa (b) — bringup del receptor en la 2.a G3 — OK (10 de diciembre, 1.a vez en esta unidad)

Con `pigeon_current_type=za530_pro` (O4 Pro), tras deploy:

- OK: `Hooked AP enumerated 2ca3:1020 at /sys/bus/usb/devices/2-1 (speed=5000 Mbps)`; `bringup OK: hook vivo y servicio stock reactivado`.
- Pings: pre-sdrs_agent `PONG tick=3192`, post `tick=6809`, y `-Phase ping` posterior `tick=26178` (crece -> radio viva). `dump_id=0xc4670000 dump_cfg=0x00130101 dump_dst=0x731d8000 rxdfetop=0xc4680000 rfc_id=0xc4680000` (coinciden con la referencia G3 1400 upstream).
- El hook de clang (`s2_ap_hook_g3.bin 4031 B 7f10c98b30bfb565`, compilado con arm-none-eabi-gcc 14.2.1) funciona en el chip. Sin lineas de parada de la seccion 7. Pendiente: start del daemon y tune del VTX R7.

### Etapas (b)/(c) — PRIMERA RECEPCION DE VTX ANALOGICO REAL (10 de diciembre, 2.a G3)

- OK `start`: `s2_sdr_daemon v2 online` pid=5179, `link=0 signal_db=-110 frames=0` (sin senal, normal).
- OK `tune -Freq 5880 -Band R -Ch 7 -Antenna 1` contra un VTX a R7=5880 MHz (potencia minima):
  `signal_db` -110 -> -66 -> -55 -> -54; `link` 0 -> 1 (engancho); `frames` 16 -> 109 -> 225;
  `sdr-canvas.bin` con `mtime=now`. `temp_c=42`. `air_sw=s2-ap-hook-v2`, `die=Sparrow2-USB3-5G`.
- El compositor estaba en `mode=gui` por defecto (la conf se borro en el revert y no se resembro):
  `analog-on: present`, `view: placeholder -> canvas (gui)`, `seq` creciendo (21,100,175) pero
  `draws=0` -> el canvas no se dibuja bien en gui sin redibujado de la GUI. Pendiente inmediato:
  pasar a `mode=plane-punch` (NV12) para el vídeo a pantalla completa validado en Etapa 1/Paso 9.

### Etapa (d) — VIDEO ANALOGICO REAL EN PANTALLA (10 de diciembre, 2.a G3) -- LOGRADO

Cadena completa de principio a fin con codigo propio: VTX R7 -> receptor Sparrow2 (hook) -> s2_sdr_daemon decodifica -> sdr-canvas.bin -> analog-compositor plane-punch NV12 -> pantalla.

- OK `show` paso el compositor a `mode=plane-punch` (la conf `show` escribe `mode=plane-punch`, fmt=auto=NV12): `plane: acquired VIDEO0 fmt=NV12 order=0`, `punch: open GRAPH0 hole`, `view: off -> canvas`, `punch_img=yes punches=1 locate_tries=1`, `frames` 17->33->50, errors=0.
- `signal_db=-38` (VTX a ~1 m, potencia minima, sin antenas en las gafas: suficiente a corta distancia). `frames` del daemon 946->970. `link=1`.
- OBSERVADO por el usuario: **se ve la imagen de la camara del dron a pantalla completa con la UI DJI encima**, pero con mucha interferencia (aspecto 'como si no fuera el canal') y muy entrecortada.
- Hipotesis de la calidad (siguiente frente, no bloquea el hito):
  1. Entrecortado: ciclo de trabajo del receptor ~11 ms captados de cada ~111 ms -> solo fragmentos de campos; el parche L1C2 de RX continuo (documentado en ANALG3N_ANALISIS_GEMINI.md) es la palanca.
  2. Interferencia/'otro canal': revisar estandar de video (NTSC vs PAL) en fm_cvbs_demod y afinar la frecuencia exacta del VTX con `-Phase scan` (R7 Raceband = 5880 MHz asumido; el usuario confirma R7 pero no la frecuencia exacta de su VTX).
- El usuario apago el VTX para que no se caliente (banco). La radio sigue 'tomada' (volatil).

## 7. Riesgos y puntos de parada

Regla general: ante cualquier punto de parada, **no repetir el paso**;
guardar el log (`framework\sdr\build\logs\`), apagar y encender las gafas y
anotar la salida en esta bitácora.

| Momento | Salida | Lectura | Acción |
|---|---|---|---|
| Preflight | `device`/`build` distintos de `e3t_zv902`/`38460`, `uid` ≠ 0 o `selinux` ≠ `Permissive` | Unidad o sesión no previstas | El script se detiene; corregir sesión (a1–a2) |
| Preflight | `pigeon_current_type` distinto de `za530_pro` (p. ej. `za530_lite`) | Los símbolos del hook podrían no casar | **Parar** y documentar; la comprobación de `0x898` protegería, pero no conviene llegar a LK sin analizarlo |
| Preflight | `WARN … differs`, `plain_checksum differs`, sin `2ca3:1020`, servicio no `running`, sin `gpio0/value` | Estado o firmware distintos del dump 1600 | Parar y documentar |
| Bringup | `brload failed`, `did not enumerate`, `Did not receive LK ']' prompt`, `fbflash … failed` | El arranque volátil no siguió el camino de 1400 | El script se detiene: **apagar y encender** |
| Bringup | `Unexpected word at 0x898 (expected 0000a625 …)` | El `ap.img` en RAM no es el de los símbolos del hook (fail-closed **antes** de cargarlo) | Apagar y encender; anotar la palabra leída |
| Bringup | `L1C 0x71047084 mismatch (skipping band expansion)` | Tabla L1C distinta; solo ~5725–5874 MHz | Aviso: seguir solo con canales en ese rango o parar |
| Bringup | `Hooked AP did not enumerate 2ca3:1020!` o sin `[+++] … PING OK` | El AP con hook no arrancó o no responde | Apagar y encender |
| Bringup | `init.svc.dji_sdrs_agent did not report 'stopped' within 5s` | El servicio tardó en parar | Observar; si después falla `brload`, apagar y encender |
| Daemon | Sin `v2 online`, `ERROR: Sparrow2 2ca3:1020 usb0bulk10 not available` o `AP hook ping failed` | El hook no está vivo o la interfaz 10 está ocupada | `-Phase status`; si no hay `PONG`, apagar y encender |
| Sintonía | `link=0` y `signal_db` ≤ −90 con el VTX cerca | Canal o antena equivocados, o banda no ampliada | Revisar frecuencia; probar `-Antenna 2` o `0`; no subir la potencia del VTX |
| Sintonía | `sdr-canvas.bin` sin actualizar (`mtime` viejo) | El bucle analógico no captura | `-Phase status`; si el daemon murió, `-Phase stop` y apagar y encender |
| Compositor | `dji_glasses` cambia de `pid`, UI congelada, crash o reinicio de las gafas | Interacción no prevista | `-Phase hide`; si no se recupera, apagar y encender y volcar con `& $test -Phase verify` |
| Compositor | `stats: … errors>0` o `punch_img=no` | Empuje del plano o perforación fallida | `-Phase hide` y documentar |
| Cualquiera | `temp_c` de `analog.status` sube sin parar | Carga sostenida | Detener (`-Phase stop`) y dejar enfriar; anotar el valor |

Riesgos de fondo:

- 🟡 **Solo recepción:** el hook bloquea `TXDFE` (`is_write_forbidden()`, `rb=0xe0000001` en upstream;
  `framework/vendor/opendji/findings/sdr/rxdfe-and-iq-streaming.md`), pero
  nada de esto se ha ejecutado en nuestra unidad.
- **Sin enlace digital** durante la prueba: es una prueba de banco; no volar
  un equipo DJI con las gafas en este estado.
- **VTX:** siempre con antena, a potencia mínima y respetando la normativa
  local de 5,8 GHz.
- 🟡 **Hook de clang:** si se usa `-HookToolchain clang`, es la primera vez
  que un hook de ese compilador corre en un chip (fallo recuperable apagando
  y encendiendo).
- 🟡 **Parche LK `0x6110bcc9` en 1600:** solo respaldado por terceros; si LK
  no arranca el AP tras el disparo, aparecerá `Hooked AP did not enumerate`.

### Frente de calidad de imagen (10 dic) — diagnostico

La imagen real se ve pero entrecortada y con 'interferencia'. Causa identificada (no bloquea el hito):
nuestro hook (`s2_ap_hook.c`) solo mitiga el duty-cycle del firmware O4 (~51 ms ON / ~60 ms OFF) con sonda `IQ_FLAG_WAIT_ACTIVE` de 1 ms; **no** aplica el parche L1C2 de RX continuo. Resultado: solo se capturan fragmentos de campo -> saltos y auto-deteccion NTSC/PAL inestable.

Palanca (de ANALG3N_ANALISIS_GEMINI.md, parche verificado que da 44-52 fps en G3): bloquear `rx_state==2` al 100% en L1C2 -> verificar `0x7302a860 == 0xfaf1fbb2` y parchear 5 palabras (`0x7302a710`, `0x7302a798`, `0x7302a79c`, `0x7302a860`, `0x7302a890`); dwell/estado en `0x71248f48`/`0x71248f4c`. Secundario: exponer `detected_std`/hsync/vsync en `analog.status` (hoy solo en el HUD del canvas) y permitir forzar NTSC/PAL (hoy solo AUTO). En curso en rama aparte.

### Medicion con L1C2 RX continuo + compositor 60fps (10 dic, 2.a G3) — parcial

`bringup` aplico el parche: log `L1C2 continuous RX lock applied (rx_state=2...)`. VTX R7, Antena 1.

- Daemon: `frames` 25 (uptime 5 s) -> 703 (uptime 84 s) = **~8,6 cuadros/s** (antes del parche ~7,2). `detected_std=NTSC`, `force_std=auto`, `hsync` y `vsync` subiendo (ahora expuestos en analog.status). `signal_db=-37/-38`, `link=1`.
- Compositor (`stats` plane-punch): `shown≈85 received≈85 discarded=0 pending=0` por ventana de 10 s = **~8,6 cuadros/s mostrados, 0 descartes** -> el compositor NO es el limite (render_us medio ~11 ms, podria ~90 fps; `source=file` inotify). Confirmado: el cuello de botella es la PRODUCCION del daemon.
- ❌/🟡 **El L1C2 solo no alcanza 44–52 fps.** El limite de nuestro daemon es la captura por rafagas de IQ por USB (campo a campo), no la ventana de silencio. La palanca que falta es la demodulacion FM en el Cortex-M7 del chip (`CMD_IQ_FIELD_FM=15`, FM-S8 1 B/muestra, -4..8x trafico USB) descrita en `ANALG3N_ANALISIS_GEMINI.md` 3.1; es un cambio de hook/daemon mayor, nuevo frente.
- Pendiente visual del usuario: si la imagen se ve mas completa/estable (aunque el fps sea similar) y si el color es correcto con NTSC.

### Resultado visual (10 dic, usuario): laggy, sin nitidez, sin color (B/N)

Con L1C2 RX continuo + compositor 60fps, el usuario ve la imagen del dron **muy lagueada, poco nitida y en blanco y negro** (sin color). Consistente con la medicion (~8,6 fps, capturas parciales):
- fps bajo = produccion del daemon ~8,6/s.
- B/N = el demod engancha luma (hsync/vsync suben) pero NO cierra la portadora de color con capturas fragmentadas (`color_locked=0`).
- poca nitidez = llegan fragmentos de campo, no campos completos.

**Conclusion:** el techo es la captura por rafagas de IQ por USB. El unico camino a video fluido, nitido y en color es la **demodulacion FM en el Cortex-M7** (`CMD_IQ_FIELD_FM=15`, FM-S8, streaming continuo color 15.36 MB/s) descrita en `ANALG3N_ANALISIS_GEMINI.md` 3.1. Es el siguiente frente grande (RE+hook+daemon), sin hardware para empezar. Hito actual: cadena completa demostrada (video analogico real en pantalla); calidad pendiente de ese frente.

## 8. Pendiente

- Ejecutar §6 en la G3 (lo hace el dueño) y anotar aquí las salidas reales:
  perfil de la 2.ª unidad, palabra en `0x894`, resultado de la Banda 4,
  `PONG`, `signal_db` por canal y lo que se ve con `show`.
- Compilar el hook con `arm-none-eabi-gcc` (no instalado en este PC) y
  registrar tamaño y hash.
- Validar en hardware la captura de par MRC (AUTO en G3) y las máscaras
  `0x01`/`0x02` (`s2_diversity.h`, `TODO(hw-verify)`).
- Medir fotogramas por segundo reales del canvas en G3 y decidir si se
  adopta el parche L1C2 de RX continuo y la demodulación en el chip que
  documenta [`ANALG3N_ANALISIS_GEMINI.md`](ANALG3N_ANALISIS_GEMINI.md) §3.1 y §4 (P1).
- Integración en `docs/INDEX.md` y `docs/HANDOFF.md` (coordinador).

## Commits

| Hash | Asunto |
|---|---|
| `03c4d08` | `docs(sdr): abrir bitacora ANALOG_RF_BRINGUP_G3_1600` |
| `c4029ee` | `docs(sdr): inventario 1600, builds y pruebas host del receptor G3` |
| `cb31d10` | `feat(sdr): rutas opcionales --hook-bin/--usb3-ctl en s2_ap_bringup` |
| `8fc13be` | `feat(sdr): Invoke-AnalogRfG3.ps1, receptor analogico G3 1600 por fases` |
| `49e8113` | `feat(sdr): -Antenna en la fase tune de Invoke-AnalogRfG3` |
| *(este commit)* | `docs(sdr): procedimiento por etapas, riesgos y pendientes del receptor G3 1600` |

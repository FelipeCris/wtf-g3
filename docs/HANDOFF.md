# HANDOFF — Continuación de Investigación `<REPO_ROOT>` (DJI Goggles 3 × the third-party framework × DJI Assistant 2)

> **Fecha de emisión:** 2026-11-25 17:10 COT  
> **Audiencia:** Agente receptor que inicia con **cero contexto previo**.  
> **Punto de partida obligatorio:** Lee este documento completo y luego consulta [`INDEX.md`](INDEX.md) según la tarea que te asigne el usuario.

> **RESUMEN DEL ESTADO AL 10 DE DICIEMBRE, TARDE (leer primero).** 2.ª G3 fw `01.00.1600` build `38460`.
> - ✅ Vídeo analógico real en pantalla con cadena propia (Sparrow2 + daemon + compositor `plane-punch`).
>   Calidad: ~8,6 cuadros/s y en blanco y negro. **FM-S8 en el M7 no llega a tiempo real** (lectura del anillo
>   no cacheable, ~250 ns/muestra vs 65): `temas/FM_S8_M7_RATE.md`. Hook v2 con `fmdiag` pendiente en gafas.
> - ✅ **Analógico del tercero RESUELTO (2026-12-10, noche):** stock za530_pro 2024-12-11 con el DSP reescrito en sus ~200 KB finales (FM/CVBS); se carga saltando la auth de la LK (parche RAM) + reúso de keystream para cifrar sin la clave TBIE. Firmware del tercero y stock descifrados en `captures/`; bypass reproducible. **Reanudar RE del DSP → `temas/HANDOFF_DSP_RE.md`.**
> - ❌→✅ **CORREGIDO (2026-12-10, noche):** el tercero carga `bootarea/scp/pwr/ipc` stock y `cpnvram` de la unidad, pero **`dsp/l1c/cp/ap` NO son stock**: son 4 imágenes `IM*H` PRAK/TBIE que no están entre las 55 stock y que suman el tamaño de su objeto sellado (1,75 vs 1,77 MB). El objeto sellado **sí va al módem**. Ver `temas/SEALED_OBJECT_RE.md` §CORRECCIÓN y `temas/FRIDA_TRACE_ANALOG.md`. Texto anterior, superado: «~~el tercero carga **firmware STOCK** (`brload /vendor/modem_firmware/sparrow2/bootarea.img` + `fastboot` desde el perfil `za530_pro`), **idéntico a nuestro bringup**; no es propietario. El objeto sellado de 1,7 MiB es su código del lado AP, no va al módem~~».
> - ✅ **El framework de terceros no discrimina en el M7 ni en el A53 del host**: recibe banda base **ya
>   demodulada** (escalar), así que la demod ocurre **del lado del dispositivo**. 🟡 **ABIERTO (no cerrar):**
>   qué carga por `brload` durante `load-candidate` — ¿firmware stock, un blob de **configuración/registros**,
>   o un parche? — y cómo el stock llega a emitir ese escalar. **NO es un firmware propietario** (muro TBIE/OTP).
>   Pendiente: capturar lo inyectado y comparar hashes/cabecera (`temas/SPARROW2_FW_FINGERPRINTS.md`). Su host
>   gasta ~2 núcleos en tiempo real (FIFO 10/49, RR 2) y deja la CPU al 85–99 %: `temas/THIRDPARTY_ANALOG_OBSERVE.md`.
>   🟡 **Nuevo rumbo en curso:** sacar el M7 del lazo (RAW zero-copy → discriminación en el A53): `temas/ANALOG_RAW_A53.md`.
> - ✅ **Decisión del pipeline analógico (2026-12-12):** tras analizar **AnalG3N** (MIT, fork de OpenDJI, 44–52 FPS
>   en G3), el rumbo bueno **no** es IQ crudo al host sino **demodular arriba**: adoptamos su **front-end en el
>   M7** (demod FM+MRC con LUT `atan2` en ITCM → FM-S8 1 B/muestra, parche L1C2 de RX continuo, URB async; corrige
>   `IQ_DUMP_DST` G3 a `0x73278000`) y aportamos la **salida por plano VOP de hardware** (0 % CPU) + arranque sin
>   parchear binarios stock. MRC de 2 antenas pasa a ✅ confirmado. Decisión, procedencia clean-room/atribución y
>   **gates de publicación** en `temas/ANALOG_PIPELINE_DECISION.md`; diagrama en `diagramas/dsp-pipelines.html`.
>   🟡 Todo pendiente de prueba en gafas. **Felipe planea publicar la investigación** → scrub de historial pendiente.
> - ✅ Panel lateral derecho validado en gafas (`control-panel` v0.2.1): abre solo con la interfaz limpia
>   (foco en `DuOSDView`), menús direccionales y mapa físico del 5D (`CONTROL_PANEL_NATIVE_MENU.md` §9.8).
>   🟡 v0.2.2 (clic stock del 5D, `CONTROL_PANEL_KEY_SOUND.md`) y 🟡 v0.3 (barra Plugins/Settings/Info,
>   cascada, interruptor nativo, ajustes A/B, `CONTROL_PANEL_V03.md` §7) **pendientes de probar en gafas**.
>   **v0.3 probado en gafas** (`CONTROL_PANEL_V03.md` §8): barra, cascada, interruptor, A/B y clic OK, con una
>   caída en `stage=scan` y el panel muerto tras el modo seguro. 🟡 **v0.3.1** lo corrige en host y NDK (apertura
>   por foco; escaneo de cajones opcional y en pausa con el panel abierto): `temas/CONTROL_PANEL_V031_FIX.md` §5.
> - ✅ Menú del framework de terceros observado opción por opción: comandos `goggles-ui.*` y estado en archivos
>   A/B propios: `temas/THIRDPARTY_UI_OBSERVE.md`. Durante su analógico **ADB no responde**: medir con el
>   registrador en el dispositivo (`framework/sdr/Measure-ThirdPartyAnalogRate.ps1`, `-Rt` usa FIFO 1).
> - ✅ Crash de primer arranque resuelto (guard `McTutorial` en el loader). Perfil de radio `za530_pro`
>   (O4 Pro emparejada) antes de `bringup`.
> - Pendiente en gafas, por orden: v0.3.1 del panel; `fmdiag` + `lut`/7,68 MHz; luego `rawbench` del nuevo rumbo.
>
> - Limpieza (10 dic): archivados 12 workspaces/worktrees de Paseo y eliminados 10 worktrees de agentes en
>   `.claude/worktrees/` + 48 ramas locales, todo ya integrado en `main` (`git worktree remove` / `git branch -d`,
>   sin `--force`). Se conservan `D:\repo\worktrees\{research-ota,research-frontend,qwen4-rpc}` y las ramas sin
>   integrar `tools/qwen4-rpc` y `experiment/console-utf8-gemini`.

> **Inferencia local (7 de diciembre).** Para retomar el cambio de Qwen 3.8 a Qwen 4 con la RTX del PC y Metal en la MacBook, consulta [el estado y el arranque por RPC](temas/QWEN4_RPC_LOCAL.md).

> **Selector WTF-G3 Analog (9 de diciembre, integrado en `main`, ✅ validado en HW).**
> Confirmar publica `analog` en `menu.cmd` (G3 fw1600, 2ª unidad). Cancelar y
> volver a stock publican `close` (verificado en host). El daemon aplica
> `analog-on` para el menú y usa `analog.cmd` para el modo de recepción.
> [Bitácora y secuencia de prueba](temas/ANALOG_CLICK_ACTION_SOL.md).

> **Compositor del canvas analógico G3 (9 de diciembre, integrado en `main`, corrección pendiente de HW).**
> Mod `analog-compositor`: con `analog-on`, muestra `sdr-canvas.bin` en un plano
> overlay propio de VOP 0, sin tocar los planos de la GUI. **1ª prueba en la 2ª G3
> fw1600:** el gate pasó, pero `dji_glasses` entró en bucle de crash en REPOSO, tras
> abrir y leer `/dev/input/event0..3` (`crash-guard: crashes=1, 2`). **Corrección
> integrada (`9b163ee`):** en reposo el mod ya no toca `/dev/input` ni el display. El
> *peek* pasa a opt-in (`peek=on`) y solo abre la entrada con `analog-on`. Causa 🟡
> (hipótesis). Host 277/0. **✅ Etapa A validada en HW (2ª G3 fw1600):** un solo
> `start`, cero `crashes=`, `ready: ... idle touches no /dev/input, no display` y
> ninguna línea `input:`. **Etapa B en HW:** con `analog-on` el plano no abre
> (`rc=-22`, EINVAL, `plane=-1`), pero `dji_glasses` sigue vivo y la UI intacta.
> **Integrado (`67fc070`):** diagnóstico por paso de la apertura VOP
> (`vop: <paso> detail=<n> rc=<rc>`) y sondeo tolerante opt-in solo para G3; ruta N3
> idéntica (174/0). El barrido en HW mostró: el plano `VIDEO0` (4) **sí** se adquiere, pero el
> kernel solo acepta orden Z **0** (debajo de la GUI `GRAPH0`, opaca) → el plano no se ve.
> **✅ RESUELTO — modo `gui` validado en HW (10 de diciembre, 2ª G3 fw1600, merge `5f0e9ae`):** en
> vez del plano propio, el mod engancha `duss_hal_display_push_frame` (slot GOT de `libdisp_eng.so`,
> RELRO+CAS, gate por Build ID) y dibuja el canvas dentro del frame de `GRAPH0`. Con `analog-on`
> apareció en pantalla el placeholder (ventana 1280×720, marco y barra cian) sobre la GUI;
> `stats: graph0_pushes=33 draws=31 skip_*=0`, la GUI redibuja sola, formato ARGB casó, cero crashes.
> Confirmado por el usuario: **la UI stock siguió fluida** con el overlay puesto y **volvió a la
> normalidad** al quitar `analog-on`. Observación: el framework de terceros, al entrar en analógico,
> **reorganiza la UI** (oculta/reemplaza elementos stock); lo nuestro solo superpone — igualar esa
> integración es un paso de UX posterior, ligado al panel de control.
> **Modo `plane-punch` (10 de diciembre).** En la prueba del Paso 8, `VIDEO0`
> abrió en NV12 y orden 0, pero el barrido no encontró `CoreRoot` y ralentizó la GUI.
> En `fix/analog-compositor-punch-root`, el Paso 9 toma la raíz del contexto BSP
> y valida las VMT antes de perforar `GRAPH0`. Host WSL y MinGW 632/0, regresión
> VOP 185/0, build NDK r25c con único export `wtfg3_mod_entry`.
> **✅ VALIDADO EN GAFAS (Paso 9, 2ª G3 fw1600):** con `fmt=argb` el canvas ocupa toda la
> pantalla como fondo (`VIDEO0` ARGB, orden 0, `GRAPH0` perforado) y la UI DJI queda encima y
> fluida — la misma integración que el framework de terceros; `punch_img=yes`, `locate_tries=1`,
> fondo restaurado al quitar `analog-on`, primer arranque limpio. `fmt=auto` selecciona ARGB
> (`a0fdd81`). **NV12 (rama `fix/vop-nv12-video0`)** iguala los strides de 2048 B y el offset
> UV del descriptor wide del tercero. El worker registra el primer búfer aceptado.
> Host 645/0 en WSL y MinGW, VOP 219/0, NDK r25c con único export `wtfg3_mod_entry`.
> [Prueba y logs del descriptor NV12](temas/NV12_VIDEO0_SOL.md#prueba-en-gafas).
> 🟡 Pendiente de `gui`: medir el costo de dibujar en el hilo GUI, y el canvas real con el daemon.
> **Etapa 1 (10 de diciembre):** canvas en vivo sin RF (`make_test_anim.py` + `anim_loop.sh`) visto en gafas con `plane-punch`; **NV12 validado** (filas de 2048 B, colores correctos, ~12 fps frente a ~9 en ARGB) y `fmt=auto` = NV12 en `plane-punch`.
> **Aceleracion a 60 fps integrada:** conversion NV12/ARGB por filas desde cache (equivalencia bit a bit), fuente de prueba interna (`source=test`), despertar por cambio (`source=file`, inotify) e instrumentacion por fase. Host: NV12 sintetico ~1021 cuadros/s con VOP simulado (el `sleep` de 33 ms por sondeo ya no limita). Pendiente medir en gafas. [Bitacora](temas/COMPOSITOR_60FPS_SOL.md).
> **ETAPA 2 EJECUTADA — VIDEO ANALOGICO REAL EN PANTALLA (10 dic, 2.a G3 fw1600):** cadena completa VTX R7 -> receptor Sparrow2 propio (hook `s2_ap_hook_g3.bin`, bringup OK) -> `s2_sdr_daemon` -> `sdr-canvas.bin` -> `analog-compositor` plane-punch NV12 -> pantalla, con la UI DJI encima. `link=1`, `signal_db=-38`, `punch_img=yes`. Imagen real del dron visible pero con interferencia y entrecortada; calidad = siguiente frente (RX continuo L1C2; NTSC/PAL; frecuencia exacta por scan). Detalle: [ANALOG_RF_BRINGUP_G3_1600](temas/ANALOG_RF_BRINGUP_G3_1600.md).
> **Calidad analógica G3 `38460`.** Con RX continuo ya aplicado, el daemon
> produjo ~8,6 publicaciones/s con cero descartes del compositor. the third-party framework
> consume `FMS1` de 10 bits en palabras de 16 bits a 15,36 MS/s. AnalG3N
> documenta FM-S8 en M7. Quedaron listos el plan de observación pasiva y el
> contrato de implementación propio. Pendientes las lecturas en banco y
> la implementación. Bitácora y relevo.
> **Etapa 2 preparada (sin ejecutar):** receptor propio en G3 fw1600 con `framework/sdr/Invoke-AnalogRfG3.ps1`; procedimiento, riesgos y puntos de parada en [ANALOG_RF_BRINGUP_G3_1600](temas/ANALOG_RF_BRINGUP_G3_1600.md). Falta `arm-none-eabi-gcc` para el hook.
> [Bitácora](temas/ANALOG_COMPOSITOR_G3.md).

> **✅ Crash de primer arranque del panel RESUELTO (10 dic, 2.a G3 fw1600):** causa = el constructor de `McTutorial::Manager` (`libapp_util.so`) no inicializa `+0x38`; el temporizador de 1 s lo lee y cae si hereda basura del heap (nuestro mod cambiaba el heap en ese momento). Mitigacion en el loader (`framework/mods/loader/mctutorial_guard.h`): en el ctor `self_lib`, antes de `init_core`, singleton a cero (gate Build ID + huellas + GOT, opt-out `mctutorial-guard-off`). Gafas: 3/3 primeros arranques limpios (antes 2/2 caidos). `stock_closed_250` validado de paso. [Bitacora](temas/MCTUTORIAL_MITIGATION.md).

> **Panel propio G3 (9 de diciembre, integrado en `main`).**
> El diagnóstico de teclas y el prototipo del panel derecho compilan para G3
> 1400/1600 y pasaron las pruebas host con EW simulado. Ambos requieren
> habilitación explícita. **1ª prueba en HW (2ª G3 fw1600):** `panel-keydiag`
> cargó con el boot limpio, pero `logcat` vino vacío. **Causa:** el gate pasó
> (`mod loaded` implica `init()==0`) y `ready` sí se emitió, pero el buffer de logd
> se recicla en segundos. **Corrección integrada (`b63593b`):** log a archivo propio.
> **2ª prueba HW:** el log a archivo funcionó (arranque + teclas; `208` existe, Back
> parece `201`), pero surgieron dos cosas: (a) un crash en el PRIMER arranque (el
> crash-guard recuperó solo en el 2º) y (b) `stock_closed_250` siempre `unknown`
> (no encuentra el `DuDrawerContainer`). **Instrumentación integrada (`c20d59a`,
> sin fix confirmado del crash):** traza `*.trace` (mmap, sobrevive a la muerte del
> proceso) que marca la etapa del hilo GUI; fail-closed si la sesión previa murió en
> código propio; recorrido del drawer con motivo (`found/absent/depth-24/budget-1024/
> duplicate`) + censo. **Siguiente en gafas:** repetir con varios arranques y leer
> `panel-keydiag.log` + `*.trace` + tombstones (el `verify` ya los vuelca) para ver
> en qué etapa muere y qué caso del drawer se da. Luego correlacionar el 5D con `208`.
> [Bitácora](temas/CONTROL_PANEL_IMPL_SOL.md).
> **Recorrido del panel (`fix/panel-scan-budget`).** En G3 `38460` se confirmó
> el diferido. El censo midió 1073–1155 nodos, profundidad 7 y un contenedor.
> El límite de 1024 nodos explica el `unknown` persistente. El ajuste admite
> 2048 nodos, da 3 ms al escaneo y reintenta tras los dos primeros excesos
> consecutivos. Ambos mods pasaron 19 grupos host con y sin sanitizers y
> compilaron con NDK r25c. 🟡 Pendiente observar `found`, `stock_closed_250=yes/no`
> y comprobar foco y convivencia con el compositor en gafas.
> [Prueba con el harness](temas/PANEL_SCAN_BUDGET_SOL.md#prueba-en-gafas-con-el-harness).
> El crash de primer arranque en `McTutorialState` sigue bajo investigación.
> [Mediciones y tombstone](temas/PANEL_KEYDIAG_FIRSTBOOT_SOL.md).

> ## 🟢 Avance 2026-12-08 (sesión independencia/rescate) — LEE ESTO PRIMERO
>
> - **Todo el código de aportes vive ya en `visualRea` (no dependemos del fork `user/OpenDJI`).**
>   Rescate en 2 tandas a `framework/`: 1ª el loader + instalador `ro.boot.json` (estaba **local-only**,
>   sin remoto); 2ª VOP display backend, port menu-inject G3, SDR/analog v2, preflight 1600 y
>   `check_repo.py`. Procedencia nuestro-vs-base MIT por diff contra el merge-base `c140dbf` en
>   `framework/mods/PROVENANCE.md`.
> - **Build-verificado (NDK r25c + gcc host, sin instalar nada):** host tests VOP **140/0** y `fm_cvbs`
>   PASS; cross-compile aarch64 limpio de VOP/SDR; `.so` bionic de los 5 mods (menu-inject expone
>   `wtfg3_mod_entry`/`natartos_mod_init`). Self-tests host de Python (installer 30/30, `mod_toggle`,
>   `menu_actions`, `field_health`) PASS. **Nada probado en gafas.**
> - **Higiene:** `check_repo.py tree` limpio en todo el árbol; saneado el **usuario de Windows** que
>   estaba embebido en 7 archivos trackeados (regla dura: sin usernames en git).
> - **Emulación (pregunta de Felipe):** emular las gafas completas NO es factible (Exynos 9810 sin
>   modelo QEMU; VOP/DUSS/TEE/módem propietarios), pero SÍ por capas — plan con comandos **gated** en
>   [`temas/EMULACION_PLAN.md`](temas/EMULACION_PLAN.md). Pendiente tu "ok" para instalar qemu-user/AVD.
> - **Perfil 8 (Qwen local, chat único) entregó y fue auditado ✅:** **B#4**
>   ([`OPENDJI_B4_SELINUX_VENDOR_WRITE.md`](temas/OPENDJI_B4_SELINUX_VENDOR_WRITE.md), `e71b795`) — SELinux:
>   **solo `dji_services` crea `vendor_file`** (`su`/`shell` remount pero no escriben `/vendor`); state en
>   `/data/dji`/`/blackbox`. **B7** (`THIRD-PARTY_INDEPENDENCIA_MAPA.md`,
>   `aebb7a8`) — mapa de 9 componentes; **mínimo viable sin the third-party framework = #1 self_lib + #5 Vía B (hooks al EW
>   stock)**. Auditoría coord (offline): citas CIL exactas, SHA256 stock==dump confirmado, offsets de B7
>   trazan a los `RE_*` fuente (sin fabricación). Ledger en
>   `temas/THIRD-PARTY_INDEPENDENCIA_PROGRAMA.md`. Perfil 8 quedó **idle**
>   esperando tu dirección (siguiente paso técnico: prototipar la Vía B, su dominio; o verificación en HW).
> - **🔑 Precondición SELinux descubierta off-device (2026-12-09):** la política stock **no tiene
>   dominios permissive** ⇒ el instalador `g3_boot_json_install.py` (adb-root=`su`) **no puede
>   escribir `/vendor` ni `/data/local/tmp` en Enforcing** (B#4). El device debe estar en
>   **Permissive** antes del `--install` (ruta ADB/toolya; `setenforce` adb-root no sirve). Instalador
>   endurecido con gate `getenforce` (+`--allow-enforcing`); runbook HW y tracker actualizados. Es la
>   **precondición #0** del test en HW del loader self_lib.
> - **✅ Secretos movidos a keyvault local (2026-12-09):** pensando el repo como **público**, el `unit_id`
>   de la unidad y las claves AES del WS de DJI Assistant 2 (`secret_key_enc/dec`) **ya NO viven en git**
>   (redactados en 7 archivos → placeholders `‹keyvault:…›`). Viven en `secrets/keyvault.json` (gitignored);
>   `secrets/` versiona solo el loader `keyvault.py`, el `.example` y el `README` (cómo extrae cada quien
>   los suyos de SU equipo/app). `dji_ws_client.py` los carga del keyvault. `check_repo.py` endurecido
>   para bloquear su re-introducción. Ver `secrets/README.md`.

> ## 🟢 Avance 2026-12-04 (sesión the third-party framework/plugins) — LEE ESTO PRIMERO
>
> - **Objetivo #1 (ADB persistente) `✅ CERRADO EN HARDWARE`.** `adb.conf`=`persistent=1` en
>   `/blackbox/system/the third-party framework/etc/adb.conf` **sí da ADB persistente tras reboot**, confirmado por
>   cold-test real (`captures/coldtest-persist-20261204-172751/`, Paso 9 de la sesión). Ver
>   [`temas/ADB_PERSISTENCIA_GOGGLES3.md`](temas/ADB_PERSISTENCIA_GOGGLES3.md) §0/§6 y
>   [`temas/RE_WATCHDOG_BOOT_PERSISTENCIA.md`](temas/RE_WATCHDOG_BOOT_PERSISTENCIA.md). El flag
>   runtime `/dev/.the third-party framework_adb_authorized` escrito a mano **sigue sin persistir** (tmpfs, se re-sella
>   en boot) — eso es un hecho distinto y NO contradice lo anterior: la persistencia global se logra
>   por `adb.conf`, no por el flag.
> - Ya existe un **dump COMPLETO CON the third-party framework** (`captures/full-dump-20261204-160932/`, 3.9 GB, 5344
>   archivos) — ver `temas/DUMP_COMPLETO_GOGGLES_THIRD-PARTY.md`.
>   Ya **no** es cierto que "no existe backup completo con the third-party framework"; `apply-persistent` ya no es un
>   pendiente que espera aprobación, la persistencia ya se aplicó y verificó.
> - **Objetivo #2 (the third-party framework reversado a fondo) cerrado en su mayoría esta sesión:** dispatcher
>   `pluginloaderd` (`control.sock` = **NDJSON**, no PLB1; 37 verbos públicos) —
>   `temas/RE_PLUGINLOADERD_DISPATCHER.md`; la "firma" de
>   the third-party framework (`pluginloader-elf-signature`) es un comprobador de **ABI**, no cripto, y **no valida los
>   `.so` de plugins** (inyectar un plugin propio no requiere firma) —
>   `temas/RE_ELF_SIGNATURE_FIRMA.md`; el instalador sellado
>   autentica el **canal** (TEE), no el contenido —
>   `temas/RE_INSTALADOR_SELLADO.md`; inyección vía `LD_PRELOAD` +
>   shim — `temas/RE_PRELOAD_SHIM_INYECCION.md`; los 3 plugins
>   reversados a fondo: `temas/RE_PLUGIN_FONT_ENGINE.md`,
>   `temas/RE_PLUGIN_GOGGLES_UI.md` (expone API de menú
>   `the third-party framework_gui_native_menu_register_v1`), `temas/RE_PLUGIN_ANALOG_VIDEO.md`
>   (DSP propio; `libanalog_loader.so` carga firmware del módem `sparrow2`/`za530`/pigeon).
> - **Fase 5 arrancada:** plugin hola-mundo compilado (NDK r25c) en `framework/plugins/helloworld/`;
>   **P4.3 (gancho de arranque) `✅ CERRADO`** (`ro.boot.json` en `/vendor/default.prop` →
>   `/vendor/lib64/the third-party framework-gui.json` = `/system/etc/dji.json` + `self_lib` línea 657 + 2 `.so` + `chcon`,
>   sin cifrado — ver `temas/RE_BOOT_HOOK_THIRD-PARTY.md`); **instalador
>   unificado** `framework/install/install-the third-party framework.ps1` (modos `ui` y `core` en gafas limpias, staging
>   limpio verificado offline, progreso en vivo, rollback y restauración de driver a `libusb` —
>   `temas/INSTALL_THIRD-PARTY_UI_OTRAS_GAFAS.md`); backlog en
>   [`temas/IDEAS_PLUGINS_PROPIOS.md`](temas/IDEAS_PLUGINS_PROPIOS.md); primer de conceptos en
>   `temas/CONCEPTOS_PLUGINS_THIRD-PARTY.md`.
> - **Pendientes reales que siguen abiertos:** prueba en hardware (2ª G3) del hola-mundo y de
>   `install-the third-party framework.ps1 -Mode core`; el subsistema de **transmisión/radio O4** (SoC banda base
>   `sparrow2`/`za530`/"pigeon", vive en firmware stock, NO en the third-party framework — ver
>   [`temas/EXTENSION_O4_V2.md`](temas/EXTENSION_O4_V2.md)); el pipeline de vídeo digital stock;
>   **P3.1** `VARTD001`/TEE (`/dev/tee0`, opcional fuera del camino crítico); esquema completo de
>   `the third-party framework-security` (Ed25519/nonce). Ver
>   [`04_INGENIERIA_INVERSA_PENDIENTE.md`](04_INGENIERIA_INVERSA_PENDIENTE.md) para el backlog
>   completo actualizado.

> **Actualización del 26 de noviembre.** Las herramientas de extracción OTA y ext4 ya están disponibles en el `PATH` de Paseo en este PC. La prueba con una imagen sintética pasó. Ver [Herramientas OTA en Paseo](temas/HERRAMIENTAS_OTA_PASEO.md).

> **Ghidra, 28 de noviembre.** Ghidra 12.1.4 y JDK 21 están disponibles en el host local de Paseo. Para decompilar por nombre de función, usar `DecompileFunctions.java` con `scripts/Invoke-GhidraHeadless.cmd`. El flujo pasó una prueba sobre `libduml_payload.so`. Ver [comandos y diagnóstico de scripts](temas/GHIDRA_HARNESSES.md).

> **Actualización del 28 de noviembre.** Cierres en disco documentados y commiteados (`f4510c8`, `113d042`, `78c4bd7`):
> - **DUML:** `temas/LIBDUM_PROTOCOL_CORRELATION.md` — `libduml_rpc/dn/payload` conectadas al framing v1 y `dumlv1_summary.json`.
> - **Recuperación Unidad A:** [`temas/RECOVERY_INVENTORY.md`](temas/RECOVERY_INVENTORY.md) — cobertura por partición (`baseline-20261124`).
> - **ADB:** [`temas/ADB_LOSS_DECISION.md`](temas/ADB_LOSS_DECISION.md) — línea temporal `session-04`, watchdog como hipótesis.

> **Auditoría del 4 de diciembre.** (1) **LOGH:** los `.enc` exportados se cifran **en las gafas** (`liblog_util.so` + clave derivada en TEE vía `libamt_util.so`), no en `DJILog.dll` del PC; la captura Frida de la clave pasa a prioridad baja — ver [`temas/LOGH_ENC_PROVENIENCE_AND_INVENTORY.md`](temas/LOGH_ENC_PROVENIENCE_AND_INVENTORY.md) §0. (2) **Plan con gafas:** paso 0 pasivo (drivers `MI_04`, no actualizar firmware, certificado MITM) y baseline del par limpio **antes** de instalar the third-party framework, porque tras instalarlo the third-party framework bloquea ADB — ver [`TODO_GAFAS.md`](TODO_GAFAS.md). (3) `capture-kit`: `master.js` con `DeviceIoControl` corregido (índices de argumentos) y hook `CloseHandle`; `run-the third-party framework-opera.ps1 -KeepAdb -RemoveMitmCertOnExit`; `clean-failed-captures.ps1` mueve a cuarentena en lugar de borrar.

> **Avance mayor — ADB, 4 de diciembre.** Se resolvió el mecanismo de ADB en las gafas CON the third-party framework (ver [`temas/ADB_PERSISTENCIA_GOGGLES3.md`](temas/ADB_PERSISTENCIA_GOGGLES3.md), referencia consolidada):
> - `toolya.exe adb --yes` (`cmd_id 0x64`) **✅ SÍ da ADB root transitorio** (~1.7 s; el watchdog de the third-party framework revierte en ~4–5 s). Confirmado shell `uid=0` y banner `e3t_zv902`.
> - Escribir el flag `/dev/.the third-party framework_adb_authorized` a mano **❌ NO persiste** (está en tmpfs; se borra en boot) — descartado empíricamente con cold-test. **Esto NO significa que "ADB no persiste" en general**: la persistencia global sí se logra (ver punto siguiente).
> - La persistencia real la da el helper oficial **`the third-party framework-device-access persistent`** (o escritura directa como root), que escribe `/blackbox/system/the third-party framework/etc/adb.conf` (`persistent=1`, partición persistente). RE completa del binario (desensamblado): sin gate de peer/uid.
> - **✅ HECHO y CONFIRMADO EN HARDWARE (cold-test, Paso 9):** se ejecutó la persistencia (`capture-kit/set-persist-manual.ps1` / `apply-persistent.ps1`) y se verificó con reboot + cold-test real — ADB arriba **sin toolya**, `sys.usb.config=…,acm,adb`, sin reversión (`captures/coldtest-persist-20261204-172751/`). **Objetivo #1 (ADB persistente) cerrado.** Con root estable se hizo además la **extracción completa de las gafas-con-the third-party framework**: `captures/full-dump-20261204-160932/` (3.9 GB, 5344 archivos) — ver `temas/DUMP_COMPLETO_GOGGLES_THIRD-PARTY.md`. Ya existe backup completo CON the third-party framework (los baselines de 4.6 GB siguen siendo el baseline SIN the third-party framework, útil para diff).

---

## 1. Misión y Contexto

Este proyecto investiga a nivel forense y de ingeniería inversa la plataforma **DJI Goggles 3 (`e3t_zv902`, Exynos 9810, Android 9 API 28, kernel `5.4.123-rt59`, FW base `01.00.1600` / `38460`)** en dos frentes:

1. **Mod comercial the third-party framework (`the third-party framework.technology` / `the third-party framework-companion.exe 0.1.20`):** Ya se capturó una instalación completa en 5 capas (`captures/session-20261124-04/`) con baseline eMMC previo (`snapshots/baseline-20261124/`, 26 particiones raw = `7.29 GiB`). Toda la documentación dispersa de múltiples agentes anteriores (`analysis/`, `gem/`, `REA-QWEN/`, `capture-kit/`, `snapshots/`, `env/`) **ya fue auditada al 100 % y unificada en `<REPO_ROOT>\docs\`**.
2. **Canal oficial DJI Assistant 2 (`2.1.40.0`) y Firmware `IM*H` v2 (Ruta E):** Ante el bloqueo criptográfico offline de los contenedores `VARTD001` de the third-party framework (clave envuelta por TEE `/dev/tee0`) y firmas Ed25519 (`packages.pub`), el proyecto giró el 25-Nov hacia la infraestructura oficial de DJI Assistant 2, con 3 capturas reales (`captures/dji-originalfirm-install{,2,3}/`), claves AES-256-CBC recuperadas del WebSocket local (`:19870`), cliente listo (`REA-QWEN/scripts/dji_ws_client.py`) y 6 releases `IM*H` v2 analizados (`01.00.0900`–`1600`).

---

## 2. Archivos Relevantes (Leer Bajo Demanda, NO Releer Todo `<REPO_ROOT>`)

La base unificada en `<REPO_ROOT>\docs\` reemplaza tener que buscar en 51 documentos dispersos:

- `<REPO_ROOT>\docs\INDEX.md` — Tabla de ruteo ("cuándo leer qué") y glosario.
- `<REPO_ROOT>\docs\01_ESTADO_ACTUAL.md` — Semáforo por componente, bloqueos activos y **9 contradicciones ya resueltas + 6 abiertas**.
- `<REPO_ROOT>\docs\02_CONOCIMIENTO_CONFIRMADO.md` — Verdad técnica consolidada con citas exactas a archivos fuente.
- `<REPO_ROOT>\docs\03_HISTORIAL_ESFUERZOS.md` — Cronología de sesiones anteriores y **lista exhaustiva de callejones sin salida ❌**.
- `<REPO_ROOT>\docs\04_INGENIERIA_INVERSA_PENDIENTE.md` — Backlog priorizado (`P0` → `P3`) con experimentos concretos.
- `<REPO_ROOT>\docs\05_PAYLOADS_Y_ARTEFACTOS.md` — Payloads, comandos USB/DUML/PLB1/WS, claves, hashes y scripts disponibles.
- `<REPO_ROOT>\docs\06_INVENTARIO_FUENTES.md` — Mapa completo de fuentes y duplicados (~19.6 GB en `session-20261124-06`).
- `<REPO_ROOT>\docs\temas\PROTOCOLOS_Y_FORMATOS_BINARIOS.md` — Layouts byte a byte (`DUML v1`, `DUSS 0xDEAD1221`, `PLB1`, `VARTD001`, `WRAP`, `VPSIGN01`, `THIRD-PARTYBND`, `IM*H v2`, WS AES-256-CBC).
- `<REPO_ROOT>\docs\temas\THIRD-PARTY_ON_DEVICE_Y_RECOVERY.md` — 6 ELFs, 6 scripts, 37 RPCs públicos de `pluginloader-bulk`, `libgoggles_ui.so` (47 cmds), `the third-party framework-removal` y playbook teórico.

---

## 3. Estado Exacto Actual

> **Actualización 2026-12-11 (sesión 2 unidades G3).** Ver bitácora
> [`temas/SESION_ADB_FRAMEWORK_V2_20261211.md`](temas/SESION_ADB_FRAMEWORK_V2_20261211.md) y
> procedimiento [`temas/REINSTALAR_FIRMWARE_DJI_STOCK.md`](temas/REINSTALAR_FIRMWARE_DJI_STOCK.md).
> - **Unidad de pruebas (2ª G3) devuelta a STOCK y limpia:** reflash oficial DJI Assistant
>   (hay que elegir versión **distinta** a la instalada, p.ej. 1500→1600; misma versión = no-op por
>   `same version!`) tras neutralizar el `the third-party framework-upgrade-guard` (bind-mount sobre `/system/bin/dji_upgrade`
>   → error `1-214-2`/`0xd6bc00`). `/blackbox` purgado (96%→8%); `/blackbox/system/the third-party framework` borrado del
>   todo con SELinux permissive. Reinicio limpio verificado. Script reutilizable
>   `capture-kit/clean-goggles.ps1` (modo informe por defecto; borra con `-Execute`).
> - **Unidad con v2 funcionando (referencia):** ADB por congelado del watchdog; capturas
>   `captures/v2-ref-working-20261211/` y `captures/v2-analog-live-20261211/` (manifiestos en `temas/`).
>   **analog-video SÍ da `result=0`** cuando se selecciona la fuente analógica y hay señal (Core acepta
>   la *receiver transaction*); el `result=-1` de la unidad de pruebas = ese enganche nunca ocurrió.
> - **Capas de `pluginloaderd`:** es el *command service*. Congelarlo tras el boot **no** corta el runtime
>   ya inyectado (vive en `dji_glasses` + daemons `bulk`/`log-tcp`): el **vídeo analógico sigue**, pero el
>   **menú/overlay de plugins** (goggles-ui ↔ control.sock) queda "command offline" hasta `kill -CONT`.
> - **Modelo de plugins:** en la instalación correcta los features van **disabled/on-demand** (no en
>   `var/state/enabled`); forzarlos a **enabled/preload** (como en la sobreescritura) da un toggle visible
>   pero inerte. La instalación limpia debe replicar disabled/on-demand.

### Qué ya está COMPLETADO ✅
- **Baseline pre-mod inmutable (`snapshots/baseline-20261124/`):** 8 mounts `tar` + 26/26 particiones raw eMMC (`7.29 GiB`, `ext4`/`exFAT` sin cifrar; solo `normal`/`scp`/`tos` cifrados `PRAK`+`TBIE`).
- **Análisis pasivo de the third-party framework:** 12 uploads (`81.76 MB`) y 16 downloads reconstruidos 100 % MD5 (`REA-QWEN/artifacts/`); layout **`gui-v1`** confirmado (`/vendor/default.prop` → `the third-party framework-gui.json` → `libthe third-party framework-gui-boot-*.so`; `/vendor/lib64/gps.default.so` intacto stock; `/system` nunca `rw`); 37 RPCs públicos de `pluginloader-bulk` (incl. `device.adb.{temporary,persistent,disable}` y `the third-party framework.remove.{prepare,start}`); análisis completo de `libgoggles_ui.so` (449 funciones, inline hook ARM64, 0 red externa/DRM); 640 flujos API the third-party framework decodificados.
- **Análisis inicial DJI Assistant 2 / `IM*H` v2:** `app.asar` extraído; claves WS `:19870` AES-256-CBC verificadas (`ENC=‹keyvault:ws_secret_key_enc›`, `DEC=‹keyvault:ws_secret_key_dec›`); 15 objetos `IM*H` validados en 6 releases (`01.00.0900`–`1400` son ZIP OTA Android en claro; `1500`–`1600` cifrados `UFIE`; **`antirollback="0"`** en los 6); protocolo USB `0x00/0x2A` (`2A→BC`) validado byte a byte contra CDN.
- **Consolidación documental:** 100 % de los docs existentes sintetizados en `<REPO_ROOT>\docs\`.

### Qué NO está hecho / sigue BLOQUEADO 🟡🔴
- ~~**Estado físico actual de las gafas SIN VERIFICAR**~~ ✅ **Verificado (2026-12-04):** las gafas tienen **the third-party framework instalado y activo** (`/blackbox/system/the third-party framework/` presente, `pluginloaderd` corriendo con watchdog), y **`toolya.exe adb --yes` SÍ da ADB root** (transitorio). Binarios de the third-party framework extraídos a `captures/pull-core-145521/` y `captures/devaccess-150253/`. ~~**Falta aún:** snapshot/extracción COMPLETA con the third-party framework~~ ✅ **Hecho:** `captures/full-dump-20261204-160932/` (3.9 GB, 5344 archivos, the third-party framework incluido).
- ~~**ADB persistente SIN ACTIVAR**~~ ✅ **ACTIVADO Y CONFIRMADO EN HARDWARE (2026-12-04):** `adb.conf`=`persistent=1` aplicado y verificado por cold-test real (`captures/coldtest-persist-20261204-172751/`, Paso 9) — ADB arriba sin toolya, sin reversión tras reboot. **Objetivo #1 cerrado.** Ver [`temas/ADB_PERSISTENCIA_GOGGLES3.md`](temas/ADB_PERSISTENCIA_GOGGLES3.md) §0/§6 y [`temas/RE_WATCHDOG_BOOT_PERSISTENCIA.md`](temas/RE_WATCHDOG_BOOT_PERSISTENCIA.md).
- ~~**Extracción con the third-party framework pendiente**~~ ✅ **Hecha:** dump completo con the third-party framework (3.9 GB) vía congelado del watchdog — ver banner superior y `temas/DUMP_COMPLETO_GOGGLES_THIRD-PARTY.md`.
- **Frontend JS de `the third-party framework.technology`:** ✅ **Auditado** (23 módulos) — ver `temas/THIRD-PARTY_FRONTEND_JS_AUDIT.md`. Queda pendiente capturar en vivo los comandos namespaced de `settings_providers` (dinámicos, provienen del companion).
- ~~**4 OTAs oficiales en claro sin descomprimir**~~ ✅ **Hecho** (2026-11-26/28): los 4 rootfs `01.00.0900`–`01.00.1400` reconstruidos en `REA-QWEN/work/ota_rootfs/` y comparados en [`temas/OTA_ROOTFS_COMPARISON.md`](temas/OTA_ROOTFS_COMPARISON.md).
- **Cliente WS DJI sin probar en vivo:** `REA-QWEN/scripts/dji_ws_client.py` pasó `--selftest`, falta probar `--demo` (`get_file_list`, `download_file_list`) contra `DJIService.exe` (Ruta E).
- **Logs `.enc` LOGH sin descifrar (prioridad baja):** `S2Whole-0363-01.log.enc` (61 MB) y `index.enc`. **Corrección 2026-12-04:** se cifran en las gafas (`liblog_util.so`, cabecera tipo `7`, 16 B aleatorios en `0x4c`, clave derivada en TEE con `amt_get_derive_log_key`); el hook Frida sobre `DJILog.dll` (PC) probablemente no sirve para estos archivos. Siguiente paso en disco: decompilar `liblog_util.so`/`libamt_util.so`. Casi todo su contenido ya está legible en la baseline. Ver [`temas/LOGH_ENC_PROVENIENCE_AND_INVENTORY.md`](temas/LOGH_ENC_PROVENIENCE_AND_INVENTORY.md) §0.
- **`capture-kit`:** bugs principales corregidos (`875502e`; `DeviceIoControl` con índices de argumentos correctos y hook `CloseHandle` el 2026-12-04). Limitación: con E/S solapada (`ERROR_IO_PENDING`) no se vuelca el buffer de salida de `DeviceIoControl`.
- **Fases F y U de `PLAN.md` sin ejecutar:** Sin snapshot post-mod ni captura real de desinstalación (`the third-party framework-removal`).

---

## 4. Qué Ya Se Intentó y Falló (NO REPETIR ❌)

1. **NO intentar descifrar `VARTD001` (`core`/`font-engine`) offline:** `core.pub`/`packages.pub`/`recovery.pub` son solo firmas Ed25519; la DEK requiere secreto efímero del TEE físico `/dev/tee0`.
2. **NO asumir layout GNSS (`gps.default.so`):** Es error de reportes viejos; en Goggles 3 FW `38460` es layout **`gui-v1`**.
3. **NO usar `su -c` ni `tar --warning=no-file-changed` en las gafas:** `su` no existe/está denegado; ADB ya corre como `uid=0` (`u:r:su:s0`).
4. **NO confiar en `mitm-bodies/flows.jsonl` (leer `mitm.session.flow`) ni en `frida/dumps/` de `dji-originalfirm-install*` (usar `usb-bus.pcap`).**
5. **NO usar `capture-kit/frida/master.js` sin parchear antes** en nuevas capturas (`CloseHandle`, `usb_control_msg`, `DeviceIoControl`).
6. **NO confiar en que `stop-capture.ps1` limpió Windows:** Verificar certificado `mitmproxy-ca-cert.cer` en `Cert:\CurrentUser\Root` y driver `MI_04` (`libusb-win32` vs DJI/WinUSB).
7. **NO usar `llvm-mingw` para ToolYa** (usar el binario ya compilado `env/toolya/toolya.exe`), ni `run_probe.py`, ni flags obsoletos (`--mode proxy`, `raw_body`, `/Backup`, `adb-enable`).
8. **NO escribir el flag `/dev/.the third-party framework_adb_authorized` esperando persistencia** (❌ probado 2026-12-04): está en **tmpfs**, se borra en boot y el watchdog lo re-evalúa. La persistencia va por `the third-party framework-device-access`/`adb.conf` (`temas/ADB_PERSISTENCIA_GOGGLES3.md`).
9. **NO intentar la extracción completa de las gafas-con-the third-party framework racing la ventana de ~1.7 s:** resolver ADB persistente primero; con root estable, la extracción es cómoda.

---

## 5. Próximos Pasos Recomendados (Orden Exacto de Ejecución)

> **Checklist operativa de hardware:** todas las pruebas que requieren las gafas conectadas están consolidadas en [`TODO_GAFAS.md`](TODO_GAFAS.md) (orden sugerido C→A→B→D→E/F).

1. **`P0.1` (0 riesgo, en disco):** ✅ **Auditado** — 23 módulos JS de `the third-party framework.technology` analizados; dispatcher `device-jobs`, 13 job kinds, shell remoto `debug-support`, companion local `127.0.0.1:17843`, preflight ADB, rollout y remoción `core-removal`. Ver `temas/THIRD-PARTY_FRONTEND_JS_AUDIT.md`. Pendiente: comandos `settings_providers` en vivo.
2. **`P0.2`:** ✅ **Hecho** — ver [`temas/OTA_ROOTFS_COMPARISON.md`](temas/OTA_ROOTFS_COMPARISON.md). **Nuevo `P0.2b` (0 riesgo, en disco):** decompilar `log_init_encrypt_ctx`/`log_encrypt_fragment` (`liblog_util.so`) y `amt_get_derive_log_key` (`libamt_util.so`) para confirmar el esquema LOGH de las gafas.
3. **`P0.3` ✅ CERRADO (2026-12-04):** ADB root transitorio confirmado con `toolya.exe adb --yes`; the third-party framework presente. ADB persistente activado (`adb.conf`=`persistent=1`) y **confirmado en hardware con cold-test real** (Paso 9, sin reversión tras reboot). Extracción completa con the third-party framework hecha: `captures/full-dump-20261204-160932/` (3.9 GB). Detalle en [`temas/ADB_PERSISTENCIA_GOGGLES3.md`](temas/ADB_PERSISTENCIA_GOGGLES3.md) §0/§4–6 y `temas/DUMP_COMPLETO_GOGGLES_THIRD-PARTY.md`.
4. **`P1.1` (Ruta E viva, requiere gafas + `DJIService.exe`):** Ejecutar `REA-QWEN/scripts/dji_ws_client.py --demo` y evaluar alcance real de `get_file_list` / `download_file_list` / `download_data_file`.
5. **`P1.2` / `P1.3` (en disco):** ✅ **`P1.3` parcial:** `export_list.json` extraído de I1 (`EP 0x85`, 73,973 B, 168 logs/100 boots/addr `G-E3T`) + `EP 0x81` analizado (telemetría binaria 504 KB) — ver [`temas/I1_USB_EXPORT_EXTRACT.md`](temas/I1_USB_EXPORT_EXTRACT.md). Queda: parsear los 683 MB completos de `EP 0x85` (`.enc` grandes) y comparar con `install{2,3}`; **`P1.2`** RE de `DJIService.exe`/`fs_usb.dll` (origen `auth_key` CDN / `<md5>.cache`).
6. **`P3.2` (antes de Fase U):** ✅ Parcheado (`875502e`, 2026-11-28). `master.js`: pipes filtrados en `CreateFileW` (limpia `WriteFile`) + `try/catch` en `DeviceIoControl`/`usb_control_msg`. `mitm_addon.py`: query separada y sanitizada (`_safe_path_component`). Quedan pendientes (mejora): hook `CloseHandle` y filtro estricto `libusb0`.

---

7. **`Fase U` — Instalador propio en 2ª G3 (2026-12-05):** ✅ `install-the third-party framework.ps1 -Mode core` **completó** en la unidad limpia (tras fixes Pasos 20–23: kill-server permissive + árbol `or/`). the third-party framework Core cargado. 🟡 **En curso:** el usuario no ve las settings de the third-party framework (sonido/etc.); confirmado que las provee **goggles-ui** (no font-engine) y que se inyectan en el **menú nativo (5D)**. ✅ **Diagnosticado (2026-12-05):** goggles-ui engancha bien pero **`pluginloaderd` no arranca** porque **`/blackbox` está al 96%** y `the third-party framework_runtime_prepare` exige reserva libre (`gui-boot.log` `runtime-prepare code=6`) → Settings vacías (la pestaña de Diseño sí abre, es config local). Mismo motivo por el que **ADB no persiste** (lo aplica `the third-party framework-device-access boot` dentro del daemon); SELinux permissive sí persiste (boot-prep). ✅ **RESUELTO (2026-12-05):** la causa NO era el disco sino que el instalador deja `/blackbox/system/the third-party framework` en **0777**; `the third-party framework_runtime_prepare` lo rechaza (anti-tampering) → `code=6` → daemon no arranca. Fix `chmod 0755` (dirs) + `run/`=`0700` + reinicio físico → `pluginloaderd` arriba, Settings visibles y **ADB persistió solo**. **Pendiente:** arreglar el instalador para fijar modos al instalar (BUG #2). Ver Paso 26 y memoria the third-party framework-perms-0777-runtime-prepare. Ver `temas/SESION_GAFAS_20261204.md` Paso 24 y `temas/INSTALL_THIRD-PARTY_UI_OTRAS_GAFAS.md` §7b.

---

## 6. Restricciones Estrictas

- **NO tocar, mover ni borrar** archivos en `My Backup/`, `snapshots/baseline-20261124/`, `captures/`, `REA-QWEN/artifacts/` ni ningún archivo original fuera de `docs/` (salvo orden explícita del usuario — p. ej. si decide eliminar el clon de ~19.6 GB en `captures/session-20261124-06/`).
- **NO ejecutar comandos contra las gafas físicas** sin confirmación explícita del usuario.
- **Ignorar `.paseo`** y no reutilizar el repo viejo de ToolYa en `D:\Pipeline\...`.
- **Actualizar `<REPO_ROOT>\docs\`** conforme se cierren ítems de `04_INGENIERIA_INVERSA_PENDIENTE.md`, manteniendo siempre las marcas `✅ Confirmado` / `🟡 Hipótesis` / `❌ Descartado` y rutas relativas exactas.
- En Windows usar siempre scripts `.ps1` (Git Bash rompe `$_`) y recordar que `USBPcapCMD.exe` requiere terminal **Administrador** (`\\.\USBPcap1`).

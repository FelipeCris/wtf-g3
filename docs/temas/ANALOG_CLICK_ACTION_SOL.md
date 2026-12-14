# Acción de WTF-G3 Analog desde Status → Switch

Rama `feature/analog-click-action`. Objetivo acotado a DJI Goggles 3
`e3t_zv902`. La admisión vigente en el selector corresponde a firmware
`01.00.1600` (`38460`) y sus GNU Build IDs. En esta tarea se conserva ese gate.

## Contrato verificado

- ✅ `framework/mods/mods/analog-source/analog_source.c` recibe el botón en
  `wtfg3_custom_commit`. El baseline registra la selección. La ruta stock
  valida `pending` y el botón antes de llamar al commit original.
- ✅ `framework/sdr/s2_sdr_daemon.c` abre, lee y elimina `menu.cmd` antes de
  aplicar el comando. `analog`/`open` crean `analog-on` y `close` lo elimina.
  Publicar sobre un archivo ocupado permite que el `unlink` del consumidor
  borre el siguiente comando. Se usará publicación atómica sin reemplazo.
- ❌ El cambio de modo RF por `menu.cmd` queda descartado por el código del
  daemon. `cur_mode` comienza en digital y las ramas `set-mode` de
  `analog.cmd` manejan la sintonización y el retorno a digital.

## Cadena y estado

- ✅ Confirmar publica `analog\n`. Cancelar o confirmar una aeronave stock
  después de elegir analógico publica `close\n`. Un botón inválido o la
  cancelación de un diálogo stock conserva el estado. El hilo EW usa un
  envío no bloqueante al hilo escritor existente. Si llegan varias acciones
  antes de que el escritor las recoja, prevalece la última pendiente.
- ✅ `analog_source_ipc.h` escribe un temporal en el mismo directorio y
  publica el contenido completo con `link`. Si el destino está ocupado,
  reintenta cada 20 ms durante aproximadamente un segundo. Registra el
  error de publicación y elimina el temporal en la ruta de fallo.
- ✅ Selector → `menu.cmd` → daemon activo → creación o eliminación de
  `analog-on`. Esta señal gobierna el menú. Para conmutar el receptor, el
  daemon espera `set-mode analog band R ch N freq F` o `set-mode digital`
  en `analog.cmd`. En `framework/mods/mods/analog-menu/analog_menu.c`,
  `am_apply_actions` es un productor de esos comandos. La mera apertura
  del menú carga configuración y estado.
- 🟡 Con recepción analógica y señal, `s2_sdr_daemon.c` demodula FM/CVBS,
  actualiza `analog.status` y publica `sdr-canvas.bin`. La siguiente pieza
  es el compositor G3 que lleve el canvas a la superficie de display. El
  diseño anterior usaba `mod_display_hook.so` y `mod_sdr_view.so`. Sus
  fuentes vendorizadas en `framework/mods/mods/display-hook/` y
  `framework/mods/mods/sdr-view/` sirven de referencia. El `sdr-view` legado
  está documentado para N3 y pausa el blit mientras existe `analog-on`.
  La integración G3 debe coordinar recepción, menú y presentación del canvas.

## Validación

- ✅ `sh framework/mods/mods/analog-source/test_host.sh` pasó en WSL con
  ASan y UBSan. Cubre confirmación, cancelación, retorno stock, botones
  inválidos, buzón ocupado, consumo con `unlink` y directorio ausente.
  También pasan las pruebas existentes de Build ID, LUT y RELRO.
- ✅ `sh framework/mods/mods/analog-source/build.sh` compiló con NDK r25c,
  API 28 y `-Wall -Wextra -Werror`. `llvm-readelf` confirmó ELF64 AArch64
  DYN, Bionic, `NODELETE` y `wtfg3_mod_entry` como `FUNC GLOBAL DEFAULT`.
- ✅ Artefacto local ignorado `framework/mods/build/mod_analog_source.so`
  (30 528 bytes). SHA-256
  `6434e1ddc9054dd86e7472a31836c9e5ff5a617ce782789529c30b86eee54112`.
- 🟡 En gafas quedan la entrega al daemon, los permisos efectivos y la
  transición del flag. El soporte del selector para `1400` queda sujeto a
  su propio gate verificado. El firmware admitido aquí es `1600`.

## Secuencia esperada en gafas

En `/data/local/tmp/wtfg3/analog-source.log`, con el opt-in activo al
arrancar y el build admitido:

```text
gate: build-id verified libew_gls.so
gate: build-id verified libewrte_gfx_soft.11.00.so
ready: six slots installed, RELRO restored; waiting for Status > Switch
switch: native type 22 and outlet verified
switch: native type 23 locked stock=N
switch: At served WTF-G3 Analog index=N
selection: opening WTF-G3 Analog confirmation
selection: WTF-G3 Analog confirmed
ipc: menu.cmd published command=analog
```

Al pulsar Cancel en el diálogo propio, esperar `selection: WTF-G3 Analog cancelled`
y `ipc: menu.cmd published command=close`. Para comprobar el retorno a stock,
confirmar primero WTF-G3 Analog y luego una aeronave stock. Esperar
`selection: stock aircraft confirmed` y `ipc: menu.cmd published command=close`.
En ambos casos, comprobar por separado que el daemon consume `menu.cmd` y
que `analog-on` cambia según el comando. `published` confirma la entrega al
buzón. `ipc: menu.cmd failed command=… errno=…` identifica un fallo de publicación.

## Commits

| Hash | Asunto |
| --- | --- |
| `ae57bf2` | `docs(analog-source): verify the menu command contract` |
| `70e02a8` | `test(analog-source): specify menu command publication` |
| `33db51f` | `docs(analog-source): record the initial IPC test` |
| `ab10dad` | `feat(analog-source): publish G3 selection through menu IPC` |
| `01936ef` | `docs(analog-source): record verified IPC and display gap` |
| `773c5f5` | `docs(analog-source): link IPC status and compositor follow-up` |

## Prueba inicial

- ✅ `test_analog_source.c` cubre los bytes de confirmación, cancelación y
  retorno a stock, el archivo ocupado y el directorio ausente. La ejecución
  inicial en WSL detectó que todavía faltaba la implementación de IPC.

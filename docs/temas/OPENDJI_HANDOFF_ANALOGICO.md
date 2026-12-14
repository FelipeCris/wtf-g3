# Handoff — Plugin analógico en G3 (relevo a agente especialista)

> **Relevo:** el diseño/instrucciones del plugin analógico (código de bajo nivel) se delega a un
> agente especialista — **Gemini 4 Neon High** o **Qwen local vía Paseo**. El coordinador (Claude)
> revisa y verifica el entregable.
> **Este handoff documenta el estado y lo pendiente.**

## Contexto y pivote

- Pedido original: "instrucciones para crear y aprovechar un plugin analógico en OpenDJI".
- **Pivote (2026-12-08):** OpenDJI cerró nuestros PRs por política de procedencia
  (no acepta material decompilado de firmware propietario ni referencias a the third-party framework).
  Por tanto el entregable **ya no es para subir a OpenDJI**: es **documentación interna**
  para `visualRea` (y, si acaso, base para re-derivación black-box por terceros).
- Dato útil de upstream: `@MacieGx` (OpenDJI) confirmó que trabaja en una **fila ANALOG en
  "Select Aircraft"** y que el relaunch `LD_PRELOAD` desde root **no** sirve en FW 1600
  (hay que ir por `/vendor`+`dji_services`, justo lo que resuelve el Frente 3 `ro.boot.json`).

## Estado (qué hay confirmado)

- Confirmado — **Ruta the third-party framework del analógico** (la nuestra, resuelta): gate S2 del
  `libanalog_loader.so` (admit `runtime-38460.admit`, `.s2.lock` 0600, `.state` AVSTATE1
  sembrado, módem `za530_pro` vía `pigeon_current_type`). Ver
  `docs/temas/RE_PLUGIN_ANALOG_VIDEO.md`, `SESION_GAFAS_20261204.md` (Pasos 28c-32) y
  memoria `analog-video-gate-s2-loader`. Ya integrado en `install-the third-party framework.ps1 -IncludeAnalog`.
- Confirmado — **Ruta OpenDJI del analógico** (MIT, de ellos): `sdr/s2_sdr_daemon.c`
  (bringup del die Sparrow2 + `fm_cvbs_demod` + IPC `analog.cmd`/`analog.status`) y
  `mods/mods/analog-menu/`. Clon solo-lectura en `REA-QWEN/work/ext/opendji/`.
- Pendiente — un documento que explique, de forma **propia e interna**, cómo **crear y
  aprovechar** un plugin/menú analógico en G3 contrastando las dos rutas (stock
  `dji_sdrs_agent`+`za530_pro` vs bringup del die), sin binarios de the third-party framework.

## Entregable esperado

Un markdown en `docs/temas/` (p.ej. `ANALOGICO_PLUGIN_G3.md`) que cubra:
1. Las **dos rutas** para entrar en analógico en G3 y cuándo usar cada una.
2. Cómo un plugin/menú añade la entrada "Analog" y dispara la ruta (IPC/estado),
   reutilizando lo que ya tenemos (gate S2) y lo MIT de OpenDJI (daemon analógico).
3. Requisitos (perfil de módem, `.state`, permisos 0600) y límites conocidos.
4. Marcado de evidencia (ruta+binario+offset o device+build+comando+salida).

## Reglas (contrato de delegación)

- **Clean-room:** solo firmware stock DJI + código MIT de OpenDJI; **nada de binarios de
  the third-party framework**. El dump `captures/full-dump-20261204-160932/` tiene mod -> contrastar con
  `snapshots/baseline-20261124/` o la OTA `REA-QWEN/work/ota_rootfs/01.00.1400/`.
- **Cero hardware**, cero secretos/seriales/usuario/IP. Escribir solo en `docs/temas/`.
- **Commits incrementales** + bitácora propia; `git add` con rutas explícitas, `commit -F`.
- No subir a OpenDJI (su política no lo acepta). Es documentación interna.
- El coordinador revisa y verifica antes de integrar.

## Prompt listo para pegar (a Gemini Neon / Qwen local via Paseo)

```
Eres redactor tecnico. Escribe DOC MARKDOWN interno (no es para OpenDJI) que explique como
crear y aprovechar un plugin/menu de VIDEO ANALOGICO en DJI Goggles 3 (e3t_zv902, fw
1400/1600). Fuentes solo-lectura: docs/temas/RE_PLUGIN_ANALOG_VIDEO.md,
SESION_GAFAS_20261204.md (Pasos 28c-32), y el clon MIT de OpenDJI en REA-QWEN/work/ext/opendji/
(sdr/s2_sdr_daemon.c, mods/mods/analog-menu/, findings/sdr/). Compara las dos rutas:
(A) usar el agente SDR stock + perfil de modem za530_pro (pigeon_current_type) - ruta tipo
the third-party framework; (B) bringup del die Sparrow2 + fm_cvbs_demod (ruta OpenDJI). Describe como un menu
anade la entrada "Analog" y dispara la ruta via IPC/estado. Reglas DURAS: clean-room (solo
firmware stock + MIT OpenDJI, NADA de binarios/formatos de the third-party framework; contrasta con
snapshots/baseline-20261124, no con el dump modificado), cero hardware, cero
secretos/seriales/usuario/IP, escribir solo en docs/temas/, commits incrementales con
bitacora propia (git add explicito + commit -F). Marca evidencia. Al terminar: lista de
archivos, que quedo sin verificar y que excluiste por ser de the third-party framework.
```

## Commits

- *(pendiente: el coordinador commitea este handoff; el agente delegado anadira los suyos.)*

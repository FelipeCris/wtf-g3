# Handoff — RE del crash `McTutorial` en el primer arranque con `panel-keydiag`

> Estado y pendientes. Objetivo: G3 `e3t_zv902`, fw `01.00.1600`, build `38460`.
> Rama sugerida: `research/mctutorial-crash-re` (creada desde `main`, sin commits).

## Estado

- 🟡 **Pendiente 1 parcialmente resuelto** (bitácora `docs/temas/MCTUTORIAL_CRASH_RE.md`,
  commit `86b6f72`): `Manager::runStateMachine()` (`0x1b9d64`) carga `x0=[this+0x38]`
  (`0x1b9d8c`), comprueba cero (`0x1b9d90`; cero iría a `0x1b9e24`) y falla en
  `0x1b9d94: ldr x8,[x0]` porque el miembro vale **`0x74`** (no nulo, no es una dirección
  válida). El marco `libduml_osal.so+0x7020` es la llamada al callback de un **temporizador
  OSAL**. Build IDs: `libapp_util.so` `5b81dfd3…`, `libduml_osal.so` `8eab984f…`.
  No se pudo completar el resto; se sugiere continuar con otro agente especialista.
- 🟡 **Siguiente:** quién escribe `Manager+0x38` (constructor/init, setter, destructor), si el
  temporizador puede dispararse antes de la inicialización o tras la destrucción del
  `Manager` (uso tras liberar), qué objeto es `this` (`x19=0x74b0d7f900`) y por qué solo
  ocurre con `panel-keydiag` cargado.
- ✅ **Evidencia disponible:**
  - Extracto del tombstone: `captures/tombstone_panel_firstboot_20261210_extracto.txt`
    (carpeta ignorada; solo lectura).
  - Resultados en gafas y A/B: `docs/temas/PANEL_KEYDIAG_FIRSTBOOT_SOL.md`
    ("Resultado en gafas" y "A/B de primer arranque").
  - Binarios build 38460 (solo lectura): `captures/full-dump-20261204-160932/system/lib64/`
    (`libapp_util.so`, `libduml_osal.so`, `libew_gls.so`…) y `.../system/bin/dji_glasses`.
- ✅ **Hechos:** muere el hilo DJI `McTutorialState`, `SIGSEGV` en `0x74`,
  `#00 libapp_util.so (McTutorial::Manager::runStateMachine()+48)` (pc `0x1b9d94`) ←
  `libduml_osal.so` ← `__pthread_start`. Nuestra traza estaba en `stage=idle`.
  Primeros arranques tras `preboot`: `panel-keydiag` 2/2 murieron; `analog-compositor` 0/1;
  solo loader 0/1. El `Abort message` sobre `rmlsync`/`mb_channel` es ambiental.

## Pendientes

1. Desensamblar/decompilar `runStateMachine()` alrededor de `+48`: qué objeto es nulo, qué
   campo y de dónde sale el puntero.
2. Quién inicializa ese objeto y quién crea el hilo `McTutorialState`; dependencias (GUI/EW,
   teclas, servicios DUML, propiedades, archivos, tiempos).
3. ¿Carrera de arranque? ¿Qué la ensancha (retardo/E-S en frío, slots de teclas EW)?
4. Relación con `panel-keydiag` (slots GOT/RELRO de `EwBspGetKeyCommand` y
   `EwBspKeyEventProcess`; carga en frío ~1,25 s). ✅/🟡/❌.
5. Recomendación: A/B o instrumentación que confirme, y mitigación desde nuestro mod.

## Reglas

- Bitácora propia `docs/temas/MCTUTORIAL_CRASH_RE.md`, incremental, con ✅/🟡/❌ y "Commits".
- Commits por paso; `git add` solo de archivos propios; `git commit -F`. Push/merge: coordinador.
- No tocar `captures/`, `My Backup/`, `snapshots/`, `REA-QWEN/artifacts/`; no subir binarios.
- Ghidra: `scripts/Invoke-GhidraHeadless.cmd` + `scripts/ghidra/DecompileFunctions.java`
  (`docs/temas/GHIDRA_HARNESSES.md`). Documentación agnóstica. Sin hardware.

## Prompt listo para pegar

```
Ingeniería inversa estática (sin hardware) del crash de primer arranque de dji_glasses en
DJI Goggles 3 (e3t_zv902, fw 01.00.1600, build 38460). Trabaja en la rama
research/mctutorial-crash-re. Lee primero docs/temas/HANDOFF_MCTUTORIAL_CRASH_RE.md y
docs/temas/PANEL_KEYDIAG_FIRSTBOOT_SOL.md. Evidencia: captures/tombstone_panel_firstboot_20261210_extracto.txt
y binarios en captures/full-dump-20261204-160932/system/ (solo lectura). Responde los 5
pendientes del handoff con evidencia (offsets) y nivel de confianza, en la bitácora
docs/temas/MCTUTORIAL_CRASH_RE.md con commits incrementales (git add solo tus archivos,
git commit -F). Sin push ni merge; sin hardware; documentación agnóstica.
```

## Pista nueva (10 dic): mitigacion del framework de terceros

El framework de terceros registra en cada arranque de la GUI `gui-boot: tutorial fresh-allocation default armed=1` (`/blackbox/system/the third-party framework/var/log/boot-shim.log`; ver `THIRDPARTY_ANALOG_OBSERVE.md`, "Logs propios"). Encaja con nuestro hallazgo `Manager+0x38 = 0x74` (memoria no inicializada leida desde un temporizador OSAL): parece forzar que la asignacion del gestor de tutoriales salga limpia. Siguiente paso concreto: localizar en `libgoggles_ui.so`/gui-boot del framework de terceros que hace "tutorial fresh-allocation" (cadena literal) y derivar una mitigacion propia equivalente para `panel-keydiag`.

### Confirmacion por cadenas (10 dic)

`captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/share/gui-boot/libthe third-party framework-gui-boot.so` y `vendor/lib64/libthe third-party framework-gui-boot-<hash>.so` contienen: `gui-boot: tutorial fresh-allocation default armed=%d`, `gui-boot: tutorial manager already exists; leaving its live state untouched`, `gui-boot: tutorial profile rejected: allocator caller` / `allocator relocation` / `mapping permissions` / `stock image` / `stock symbols`, `gui-boot: tutorial startup profile unavailable`, y los simbolos `_ZN10McTutorial7Manager9mInstanceE` y `_ZN10McTutorial7Manager11getInstanceEv`. 🟡 Interpretacion: interceptan la asignacion del singleton `McTutorial::Manager` (getInstance -> asignador) para que su memoria salga limpia; si ya existe, no la tocan. Coherente con nuestro `Manager+0x38 = 0x74`. Siguiente paso: localizar la funcion que usa esas cadenas en `libthe third-party framework-gui-boot.so` y derivar una mitigacion propia equivalente (zero-init del Manager antes del primer `runStateMachine`), solo G3 y fail-safe.

## Estado (10 dic): causa raíz y mitigación

✅ Causa raíz estática y mitigación implementada en el loader `self_lib` (pendiente la prueba en gafas): ver `MCTUTORIAL_MITIGATION.md`.

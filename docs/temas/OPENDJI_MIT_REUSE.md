# Reutilización MIT de OpenDJI en `visualRea` — manifiesto y reglas

> **Creado:** 2026-12-08 · **Estado:** ✅ vendorizado (2026-12-08): loader, VOP, menu-inject, SDR/analog y base MIT en `framework/`. Ver `framework/mods/PROVENANCE.md`.
> **Contexto:** tras el cierre de los 6 PR (ver [`OPENDJI_ECOSISTEMA_G3_APORTES.md`](OPENDJI_ECOSISTEMA_G3_APORTES.md) §Paso 14),
> Felipe pidió *"tomar lo que podamos y nos pueda funcionar de OpenDJI"*. OpenDJI es open-source;
> **podemos** reutilizar su código **con atribución**. Este doc dice qué sirve, bajo qué licencia y cómo traerlo.

## 1. Licencia y procedencia (✅ verificado)

- **Licencia OpenDJI:** **MIT** — `Copyright (c) 2026 LAP87` (`REA-QWEN/work/ext/OpenDJI/LICENSE`).
  MIT permite uso/copia/modificación/redistribución **conservando el aviso de copyright y la licencia**.
- **Upstream:** `https://github.com/LAP87/OpenDJI.git` @ `c140dbf24e30af73329390961a078cb39a349c94`
  (`2026-12-07`, "live-verify OTA 5.8 GHz NTSC VTX decode").
- **Clon solo-lectura (ignorado):** `REA-QWEN/work/ext/OpenDJI/` (no se versiona; evidencia pesada).
- **⚠️ Matiz AGPL en `mods/`:** `REA-QWEN/work/ext/OpenDJI/mods/NOTICE` declara que el framework `mods/`
  **sigue el patrón de arquitectura** de proyectos **AGPL-3.0** (`natartos`, `toolya`, de grom-labs).
  Para **uso interno** (no distribución) esto no obliga a nada, pero si alguna vez publicáramos código
  derivado de `mods/`, hay que preservar ese NOTICE y evaluar la lineación AGPL. `sdr/` y `tools/` no
  traen ese NOTICE (MIT top-level). **Mientras no publiquemos, sin problema.**

## 2. Piezas útiles y por qué (candidatas a reutilizar)

| Pieza (en el clon) | Para qué nos sirve | Prioridad | Nota de solape |
|---|---|---|---|
| `sdr/s2_sdr_daemon.c`, `sdr/fm_cvbs_demod.{c,h}`, `sdr/test_fm_cvbs.c` | Ruta **OpenDJI del analógico** (bringup del die Sparrow2 + demod CVBS), base del frente analógico interno | **Alta** | Complementa nuestra ruta the third-party framework (gate S2); ver [`OPENDJI_HANDOFF_ANALOGICO.md`](OPENDJI_HANDOFF_ANALOGICO.md) |
| `mods/api.h`, `mods/hookkit.h`, `mods/loader/` | ABI de mods + loader base; ya **extendido por nosotros** para G3 (`self_lib`/`ro.boot.json`) en el Frente 3 | Media | Ya tenemos la versión G3 en `REA-QWEN/work/opendji-wt-boot-json/`; traer solo lo que falte |
| `mods/mods/menu-inject/` | Patrón de inyección de menú; ya **portado a G3** en el Frente 2 | Baja | Atado a N3 `0900` con offsets GOT; nuestro port G3 es lo aprovechable |
| `tools/` (scripts bringup `s2_*.py`, `die_status.py`, `safe_restore.py`) | Utilidades de diagnóstico del die/SDR | Media | Python stdlib; revisar antes de usar en hardware |

## 3. Regla de vendorización (cuando se copie código al árbol versionado)

Cuando una pieza MIT se traiga **de verdad** al repo versionado (no solo al clon ignorado):

1. Carpeta destino: `framework/vendor/opendji/<subruta-original>/` (aísla lo de terceros de lo nuestro).
2. **Conservar** `LICENSE` (MIT de LAP87) y, si viene de `mods/`, también `NOTICE`, en esa carpeta.
3. Añadir `framework/vendor/opendji/PROVENANCE.md`: upstream URL + commit `c140dbf…` + fecha + lista de
   archivos traídos + **qué modificamos** (clean-room: nuestras modificaciones marcadas con comentario
   de cabecera `// visualRea: <cambio>`).
4. Respetar `.gitignore` y el límite de 5 MiB; nada de binarios compilados (se recompilan).
5. **Clean-room intacto:** solo MIT de OpenDJI + firmware stock DJI; **nada de binarios/formatos de the third-party framework**.

## 4. Estado

- ✅ **Vendorizado (2026-12-08).** Las piezas MIT útiles + nuestros aportes viven en `framework/`
  (`framework/sdr/`, `framework/mods/`, `framework/inject/`), con `LICENSE`/`NOTICE`/`PROVENANCE.md` y
  clasificación nuestro-vs-base por diff contra el merge-base `c140dbf`. El clon `REA-QWEN/work/ext/OpenDJI/`
  (ignorado) queda solo como referencia de upstream.
- Build-verificado: host tests VOP (140/0) y `fm_cvbs` PASS; cross-compile aarch64 limpio de VOP/SDR y
  `.so` bionic de los mods (ver `THIRD-PARTY_INDEPENDENCIA_PROGRAMA.md`). Nada probado en gafas.

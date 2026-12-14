# Arquitectura del framework de plugins propio (libre, sin the third-party framework)

> **Creado 2026-12-09.** Cómo está pensado NUESTRO framework: un loader propio que arranca con el
> firmware stock y carga **plugins `.so` independientes**. Analógico, menú, fuentes… cada uno es **un
> plugin más**. **Libre y directo:** sin daemon obligatorio, sin socket, **sin TEE, sin instalación
> sellada/cifrada** (a diferencia de the third-party framework). Ver también `IDEAS_PLUGINS_PROPIOS.md` y `RE_BACKLOG_GAPS.md`.

## Capas

1. **Arranque (self_lib).** `ro.boot.json` → el stock `libduml_frwk.so` hace `dlopen` de nuestro loader
   dentro de `dji_glasses` al boot. Instalado por `framework/inject/g3_boot_json_install.py` (adb + SELinux
   Permissive, **sin cifrado ni paquete sellado**).
2. **Loader (núcleo del framework).** `framework/mods/loader/loader.c`: resuelve el directorio de mods,
   filtra candidatos, hace `dlopen` de **cada plugin habilitado** (`RTLD_GLOBAL`), con yield anti-deadlock
   del linker, crash-guard (`flock`) y kill-switch (`DISABLED`). `loader_config.h` = lógica pura (39 tests).
3. **ABI de plugins.** `framework/mods/api.h` + `hookkit.h`. Cada plugin exporta `wtfg3_mod_entry` (y/o
   `natartos_mod_init`). `hookkit` = helpers de hooking (GOT/inline/trampolín).
4. **Plugins** (`framework/mods/mods/<nombre>/`): cada uno un `.so` + `mod.json` (manifiesto) + `build.sh`.
   Habilitar/deshabilitar por marcador + `mod_toggle.py`. Ya existen: `menu-inject`, `analog-menu`,
   `display-hook`, `input-guard`, `sdr-view`; **futuro:** `analog-video`.
5. **Dibujar en pantalla** (dos caminos, según el plugin):
   - **Vía B** — hooks al Embedded Wizard stock (`libew_gls.so`) para meter filas de menú/OSD (lo que
     prototipa el perfil 8).
   - **Plano VOP/DUSS directo** — `framework/sdr/dji_vop_display.c` para empujar cuadros de vídeo.
6. **Build / empaquetado.** `framework/buildkit/Build-Plugin.ps1` compila cualquier plugin a `.so` aarch64
   (NDK r25c). Empaquetador propio: **`framework/install/Build-ModsBundle.ps1`** ✅ — produce un bundle portable
   `dist/wtfg3-mods-<stamp>.zip` (loader + plugins `.so` + `mod.json` + instaladores + `INSTALL.md` + `MANIFEST.sha256`), libre (sin TEE).

## Cómo se añade un plugin (receta)
1. `framework/mods/mods/<nombre>/<nombre>.c` con `wtfg3_mod_entry`.
2. `mod.json` con `id`/nombre/`enabled`.
3. Compilar con `buildkit` → `.so` aarch64.
4. Instalar: `push` del `.so` al directorio de mods + marcador `enabled`.
5. El loader lo carga en el siguiente arranque (o recarga).

## Ejemplo: **analógico como UN plugin más**
El plugin `analog-video` orquesta, tras `wtfg3_mod_entry`:
`bringup del módem Sparrow2 (s2_ap_bringup) → captura I/Q (RXDFE) → fm_cvbs_demod (señal→cuadros) → empuje al plano VOP (dji_vop_display)`.
**Todo ese código ya existe en `framework/sdr/`**; el plugin es el *pegamento* que lo arranca y conecta.
Se instala/desinstala sin tocar los demás plugins.

## Lo que NO hacemos (a diferencia de the third-party framework) — a propósito, por ser libre
- **Sin `pluginloaderd`/`control.sock`:** no hace falta daemon; si un plugin necesita IPC, abre el suyo.
- **Sin gate de firma / sin TEE / sin instalación sellada:** instalación **libre y copiable** a cualquier
  G3 igual. (El TEE `VARTD001` de the third-party framework es su DRM atado al equipo — no lo queremos.)
- **Sin `bulk`/routing overlay:** no manejamos desde PC; si hiciera falta, DUSS/DUML directo (documentado).

## Estado
- Loader (núcleo): ✅ código + host-tests (incl. aarch64/qemu); **falta probar en HW**.
- Plugins base: ✅ compilan a aarch64.
- Analógico como plugin: 🟡 código base en `framework/sdr/`, falta el *pegamento* de plugin.
- Empaquetador de mods: ✅ `framework/install/Build-ModsBundle.ps1` (bundle portable verificado).

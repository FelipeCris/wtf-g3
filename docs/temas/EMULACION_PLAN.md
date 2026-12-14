# Emulación del hardware de las gafas — análisis y plan (gated)

> **Creado:** 2026-12-08 · **Estado:** 🟡 PLAN (nada instalado ni ejecutado aún) ·
> **Pregunta de Felipe:** *¿podemos emular el hardware de las gafas para probar nuestro código antes de
> pasar a las gafas reales?* · **Referencia de código:** el que vive en `framework/` (loader, VOP, mods, SDR).

## Respuesta corta

- **Emular las gafas COMPLETAS = NO factible.** No existe modelo QEMU público del SoC **Exynos 9810**, y
  el valor de las gafas está en periféricos **propietarios sin modelo de emulación**: VOP/DUSS (display),
  encoder DUML, módem analógico Sparrow2/za530, TEE (`/dev/tee0`), cámara MDC. No hay imagen arrancable.
- **Pero SÍ podemos emular por capas** lo que de verdad nos interesa validar del *lado software*: la
  lógica pura, el *codegen* aarch64 y el comportamiento del **linker bionic + SELinux + propiedades** de
  Android 9 arm64. Eso cubre los riesgos reales de **nuestro** código antes de tocar las gafas.
- Lo que la emulación **nunca** probará (integración con hardware DJI real) **sigue requiriendo las 2 G3**.

## La escalera de emulación (qué valida cada peldaño y su valor)

| Tier | Qué es | Qué riesgo REAL de nuestro código valida | Factib. | ¿Tenemos? |
|---|---|---|---|---|
| **0** | **Mocks de syscalls en host** (el "kernel simulado" de los tests `test_*.c`) | Lógica pura: resolución de modo/candidatos del loader, crash-guard, parsing VOP, DSP `fm_cvbs`, conversión de color | ✅ ya | **SÍ** — `test_loader` 39/39, `test_dji_vop` 140/0, `fm_cvbs` PASS (gcc host) |
| **1** | **qemu-user aarch64** (ejecuta binarios ARM64 sobre Linux x86) | Que el **codegen aarch64** se comporta igual que en host (endianness, tamaños, alineación); correr los host-tests recompilados a ARM64 | ✅ fácil | ✅ **hecho 2026-12-09** (5/5 PASS bajo qemu-aarch64 10.2) |
| **2** | **AVD Android 9 arm64** (imagen AOSP genérica `android-28;arm64-v8a`) | **El mayor valor:** linker **bionic** `dlopen`/`RTLD_GLOBAL`, el **yield de 20 ms contra el deadlock** del linker, lectura de propiedades (`__system_property_get`), **carga de política SELinux**, `remount`+`chcon` de `/vendor` | ❌ **no en x86** | ⛔ **BLOQUEADO 2026-12-09**: el emulador 37.x rechaza imágenes arm64 en host x86_64 |
| **3** | **Re-hospedar `libduml_frwk.so` stock bajo qemu-user** | Probar *off-device* la cadena `ro.boot.json` → `dlopen(nuestro.so)` dentro del binario stock de DJI | 🟡 difícil/parcial | **NO** (requiere stubear dependencias del `.so` stock; puede no cargar sin el resto del userspace DJI) |

**Regla de oro:** Tier 0–2 validan *nuestro* software contra el SO y la arquitectura; **ninguno** valida el
*hardware DJI* (VOP/DUSS/TEE/módem/encoder). Para eso: las gafas.

## Mapeo a los riesgos concretos de nuestro código rescatado

- `framework/mods/loader/loader.c` — el **yield 20 ms** y `promote_self_global` (`RTLD_GLOBAL`) existen por un
  **deadlock del linker bionic** observado. → **Tier 2** es el único peldaño que lo ejerce de verdad
  (bionic real), aunque sin las libs DJI; valida que no hay deadlock de linker en Android 9 arm64.
- `framework/sdr/dji_vop_display.c` — parsing de ioctls/geometría/anillo de buffers y conversión BT.601.
  → **Tier 0** ya lo cubre (140/0); **Tier 1** confirma el mismo resultado en ARM64.
- `framework/sdr/fm_cvbs_demod.c` — DSP de demodulación. → **Tier 0** (PASS) + **Tier 1** (ARM64).
- `framework/inject/g3_boot_json_install.py` — fail-closed por `ro.product.device`+build. → **Tier 2**
  permitiría un *dry-run* contra un `ro.build.display.id` simulado, pero el gate ya tiene `--selftest` 30/30.

## Qué tenemos instalado hoy (host) vs qué falta

- ✅ **NDK r25c** (`clang.exe` cross-compila aarch64; ya construimos VOP/mods a `.so`/`.o` AArch64).
- ✅ **gcc host** (msys2 ucrt64 16.2.0) — corre los host-tests x86.
- ✅ **WSL Ubuntu 26.04** con toolchain instalado (2026-12-09, aprobado): `gcc` 15.2, `aarch64-linux-gnu-gcc` 15.2, `qemu-aarch64` 10.2.
- ✅ **Tier 0 + Tier 1 ejecutados:** 8/8 host-tests Linux PASS + 5/5 en aarch64/qemu (ver `THIRD-PARTY_INDEPENDENCIA_PROGRAMA.md` ledger).
- ⛔ **Tier 2 infactible en este host (x86_64):** SDK+emulator+imagen arm64 **sí se instalaron** (2026-12-09), pero el emulador 37.3.10 aborta: *"Avd's CPU Architecture 'arm64' is not supported by the QEMU2 emulator on x86_64 host"*. Google quitó ARM-sobre-x86; un AVD **x86** arrancaría pero **no carga nuestros `.so` aarch64**. ⇒ requiere **host arm64 (Mac M4 Pro)** o el device.

## Plan de ejecución — ⚠️ GATED (requiere tu autorización: instala paquetes / descarga imágenes)

> No ejecutado. Estos pasos instalan software o descargan imágenes; por las reglas de sesión quedan a la
> espera de tu "ok". Ninguno toca las gafas.

### Tier 1 — qemu-user aarch64 (en WSL Ubuntu)
```sh
# 1) instalar (una vez)
sudo apt-get update && sudo apt-get install -y qemu-user gcc-aarch64-linux-gnu
# 2) recompilar un host-test a aarch64 y correrlo bajo qemu
aarch64-linux-gnu-gcc -std=c11 -O2 -DWTF-G3_VOP_HOST_TEST \
    framework/sdr/dji_vop_display.c framework/sdr/test_dji_vop_display.c -o /tmp/test_vop_a64
qemu-aarch64 -L /usr/aarch64-linux-gnu /tmp/test_vop_a64      # esperado: 140 checks / 0 fallos
aarch64-linux-gnu-gcc -O3 framework/sdr/fm_cvbs_demod.c framework/sdr/test_fm_cvbs.c -lm -o /tmp/test_fm_a64
qemu-aarch64 -L /usr/aarch64-linux-gnu /tmp/test_fm_a64        # esperado: ALL PASS
```

### Tier 2 — AVD Android 9 arm64 (imagen AOSP genérica)
> **⛔ BLOQUEADO en host x86_64 (probado 2026-12-09):** el emulador 37.3.10 aborta con
> *"Avd's CPU Architecture 'arm64' is not supported by the QEMU2 emulator on x86_64 host"*. Solo
> corre en **host arm64** (p. ej. **Mac M4 Pro**). Los comandos de abajo quedan para ejecutarlos ahí.
```sh
# 1) instalar SDK + imagen (una vez; ~1.5 GB de descarga)
sdkmanager "platform-tools" "emulator" "system-images;android-28;default;arm64-v8a"
avdmanager create avd -n g3emu -k "system-images;android-28;default;arm64-v8a" --device pixel
# 2) arrancar headless y cargar un mod
emulator -avd g3emu -no-window -no-audio -no-snapshot &
adb wait-for-device
adb push framework/mods/build/mod_menu_inject.so /data/local/tmp/
# 3) validar linker bionic: dlopen + RTLD_GLOBAL + que no hay deadlock (sin libs DJI)
#    compilar un mini-loader con el NDK (target aarch64-linux-android28) que haga
#    dlopen("/data/local/tmp/mod_menu_inject.so", RTLD_NOW|RTLD_GLOBAL) y reporte dlerror();
#    push + adb shell para ejecutarlo. (No usar gcc del emulador.)
```
> **Nota Tier 2:** la imagen es **AOSP genérica**, NO el userspace de DJI → **no** tendrá `libduml_frwk.so`,
> VOP, TEE ni las propiedades `ro.boot.json` del arranque DJI. Valida el **comportamiento del linker/SO**,
> no la integración con el firmware stock.

## Lo que la emulación NO sustituye (sigue pidiendo hardware)

- Pickup real de `ro.boot.json` por el `libduml_frwk.so` stock en el arranque de DJI.
- VOP/DUSS (plano de display), encoder DUML, módem Sparrow2/za530, TEE, cámara MDC.
- `remount`/relabel reales de `/vendor` bajo la política SELinux **de DJI** (la del AVD es AOSP).
- Cualquier medición de rendimiento/timing representativa del Exynos 9810.

→ Estas quedan para el runbook de hardware (`OPENDJI_FRENTE3_PRUEBA_HARDWARE.md`) con la 2ª G3 y tu autorización.

## Recomendación

1. **Tier 1** primero (barato, rápido): confirma el codegen aarch64 de VOP/SDR. ~5 min tras instalar.
2. **Tier 2** (mayor valor: linker **bionic real** = riesgo del `loader.c`) **solo en host arm64** (Mac
   M4 Pro) — el emulador rechaza arm64 en x86 (ver arriba). En el PC x86 no es posible.
3. **Tier 3** solo si hace falta cerrar la duda de carga del `.so` stock *off-device* (difícil; puede no
   valer la pena frente a probar en la 2ª G3).

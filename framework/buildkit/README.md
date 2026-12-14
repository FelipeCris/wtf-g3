# `framework/buildkit/` — harness de build y pruebas del framework propio

Tooling reproducible para compilar y testear **nuestros** componentes (DJI Goggles 3,
`zv902`, Android 9 / API 28, aarch64) con el NDK **r25c**, el mismo con que se
construyeron los binarios stock/the third-party framework. Es la base para la **independencia de the third-party framework**
(Fase 5.1/5.2): cada componente que reemplace un archivo de the third-party framework se compila desde
fuente nuestra por esta vía única, en vez de líneas `clang` a mano.

> **Solo tooling.** No toca hardware ni red. Solo lee fuentes bajo `framework/plugins/`
> y escribe en el `build/` de cada plugin.

## `Build-Plugin.ps1` — compilación aarch64 del `.so` (Windows PowerShell)

```powershell
# helloworld (necesita los headers pluginloader del dump mientras no tengamos los propios):
.\framework\buildkit\Build-Plugin.ps1 -Plugin helloworld `
    -IncludeDirs '<REPO_ROOT>\captures\full-dump-20261204-160932\blackbox\blackbox\system\the third-party framework\include'

# componente propio con headers propios (cuando exista framework/include), estricto:
.\framework\buildkit\Build-Plugin.ps1 -Plugin my-loader -Werror -Strip
```

- **Entrada:** `framework/plugins/<name>/*.c` (excluye `test_*.c` / `*_test.c`) y, si existe,
  `plugin.json` (toma el nombre de salida de `runtime.library`).
- **Salida:** `framework/plugins/<name>/build/<lib>.so` (ELF64 AArch64 DYN).
- **Flags:** `-shared -fPIC -O2 -Wall -fvisibility=hidden` (+`-Wextra -Werror` con `-Werror`).
- **Reporte:** cabecera ELF, símbolos exportados y **no definidos** (`llvm-nm -D`), tamaño.
  Los no definidos (`pluginloader_*`, `the third-party framework_gui_*`, libc) se resuelven en runtime por
  `RTLD_DEFAULT` dentro de `dji_glasses` — no se enlaza nada en build.
- **NDK:** `-Ndk`, o `$env:ANDROID_NDK_HOME` / `$env:NDK`, o por defecto
  `C:\Android\ndk\android-ndk-r25c`.
- **Verificado (2026-12-08):** compila `helloworld` → `libthe third-party framework-helloworld.so` (7672 B,
  ELF64 AArch64 DYN; no exporta símbolos propios, deja `pluginloader_*` sin resolver, correcto).

## `run-host-tests.sh` — tests host de lógica pura (Git Bash / WSL)

```bash
framework/buildkit/run-host-tests.sh helloworld
framework/buildkit/run-host-tests.sh my-loader -DMY_FLAG
```

- Compila cada `test_*.c` / `*_test.c` del plugin con el compilador **host** (x86_64, no el NDK)
  y lo ejecuta; PASS/FAIL por test. Para unidades off-device (resolución de config, parsers,
  máquinas de estado), el patrón del `test_loader.c` del Frente 3.
- **Salida:** binarios + `.cc.log` en `framework/plugins/<name>/build/host-tests/`.
- Necesita un compilador host (`cc`/`gcc`/`clang`); en Windows, WSL o mingw/clang.

## Convenciones para un plugin del framework

```
framework/plugins/<id>/
  <id>.c            # fuente del componente (la lógica de hook la escribe el agente RE)
  plugin.json       # manifiesto (id, runtime.library, targets zv902, depends, commands)
  test_<unit>.c     # tests host de lógica pura (opcional, recomendado)
  build/            # salida (ignorada o pequeña; los .so no se versionan si >5 MiB)
```

Los `build/*.so` son artefactos: se recompilan; no versionar binarios pesados (límite 5 MiB).

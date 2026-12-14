# Ghidra en Paseo y otros harness

## Instalación existente

El host local de Paseo, `DESKTOP-5KO1IKU`, usa Ghidra **12.1.4 PUBLIC** en
`D:\Pipeline\Documents\Developer\REA\.tools\ghidra_12.1.4_PUBLIC` y JDK
**21.0.12.1**. La cuenta de Windows tiene persistidos `JAVA_HOME` y las rutas
de Ghidra, `support` y Java en su `PATH` de usuario. El comando `ghidra` abre
el lanzador gráfico y `analyzeHeadless` invoca el analizador por lotes.
[Guía oficial de Ghidra 12.1.4](https://github.com/NationalSecurityAgency/ghidra/blob/Ghidra_12.1.4_build/GhidraDocs/GettingStarted.md).

## Lanzador para el workspace

Desde la raíz del repositorio en PowerShell o CMD:

```powershell
mkdir .\REA-QWEN\work\ghidra-projects
.\scripts\Invoke-GhidraHeadless.cmd .\REA-QWEN\work\ghidra-projects MiProyecto -import .\programa.exe
```

El lanzador usa `analyzeHeadless.bat` del `PATH`, o la instalación indicada
mediante `GHIDRA_HOME` si se define. Conserva los argumentos del analizador y
guarda preferencias, caché y temporales bajo `REA-QWEN/work/ghidra-runtime/`.
Esto permite ejecutar Ghidra en el sandbox de Codex, donde el lanzador directo
falló al escribir `java_home.save` en AppData. Usar rutas de Windows para los
argumentos del analizador.

Desde Git Bash, con la carpeta del proyecto ya creada:

```bash
MSYS2_ARG_CONV_EXCL='*' cmd.exe /d /c 'call scripts\Invoke-GhidraHeadless.cmd REA-QWEN\work\ghidra-projects MiProyecto -import programa.exe'
```

En Ubuntu WSL, desde `/mnt<REPO_ROOT>`, el mismo comando funciona por
interoperabilidad con Windows. Se puede omitir `MSYS2_ARG_CONV_EXCL`.

## Verificación del 28 de noviembre de 2026

| Entorno | Resultado | Evidencia local |
| --- | --- | --- |
| Paseo, terminal nueva y PowerShell hijo | ✅ `analyzeHeadless` importó y analizó una clase Java sintética. CMD también resolvió `ghidra`, `ghidraRun` y los ejecutables de los proveedores locales. | `REA-QWEN/work/ghidra-validation/paseo.txt` |
| Paseo, CMD | ✅ La misma prueba pasó con el lanzador del repositorio y una ruta con espacios. | `REA-QWEN/work/ghidra-validation/run paseo-wrapper/headless.log` |
| Codex, sandbox de Windows | ✅ El lanzador del repositorio importó y analizó la clase con los archivos de estado dentro del workspace. | `REA-QWEN/work/ghidra-validation/run codex-wrapper/headless.log` |
| Git Bash y Ubuntu WSL 2 | ✅ Importación y análisis con el mismo lanzador mediante `cmd.exe`. | `REA-QWEN/work/ghidra-validation/run git-bash/headless.log` y `REA-QWEN/work/ghidra-validation/run wsl/headless.log` |

Paseo reportó un solo host con cuatro proveedores activos (Codex, Claude,
OpenCode y Antigravity ACP). La prueba cubrió el entorno local compartido y el
sandbox de esta sesión de Codex. La ejecución dentro de cada sesión individual
de Claude, OpenCode y Antigravity ACP y el arranque de la interfaz gráfica
quedan sin prueba directa.

## Decompilación desde un post-script

Usar [DecompileFunctions.java](../../scripts/ghidra/DecompileFunctions.java)
con el lanzador del repositorio. Recibe uno o más nombres exactos de función y
escribe el C de Ghidra en la salida. Desde la raíz del repositorio:

```powershell
$destino = New-Item -ItemType Directory -Force -Path .\REA-QWEN\work\ghidra-projects
$scriptsGhidra = (Resolve-Path .\scripts\ghidra).Path
.\scripts\Invoke-GhidraHeadless.cmd $destino.FullName MiProyecto `
    -import .\programa.exe -scriptPath $scriptsGhidra `
    -postScript DecompileFunctions.java funcion1 funcion2
```

El marcador `DECOMPILE_OK` confirma que todas las funciones solicitadas
produjeron C. Ghidra puede devolver código de salida 0 aun cuando un post-script
falla. En ese caso, revisar `REPORT SCRIPT ERROR` en el log.

**✅ Corrección verificada.** El post-script publicado decompiló una función de
`libduml_payload.so` desde el lanzador del repositorio. El SHA-256 del ELF
se conservó. Registro en
`REA-QWEN/work/ghidra-classpath-verification/fixed-post-script/headless.log`.

El test [Test-GhidraDecompile.ps1](../../scripts/Test-GhidraDecompile.ps1) usa
GCC para compilar una DLL sintética con dos funciones. Comprueba el C para
ambas y los errores por símbolo ausente o argumentos vacíos.
La prueba pasó el 29 de noviembre en una terminal nueva de Paseo sobre
`main` (`57d9473`). En esa misma terminal, `libduml_payload.so` devolvió
`DECOMPILE_OK` para `dn_get_dev_name`. Registro en
`REA-QWEN/work/ghidra-decompile-test-ae7fb3e2/PaseoElfRecheck.log`.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-GhidraDecompile.ps1
```

Si un agente recibe un error, reproducirlo desde su terminal con este test y
conservar el comando y el primer error del log. El post-script está en `main`
desde `79395be`. En un worktree anterior, usar las rutas del lanzador y del
directorio `scripts/ghidra` del checkout principal si la sesión puede acceder
a él.

### Diagnóstico de los primeros intentos

**✅ Confirmado.** Ghidra 12.1.4 decompiló una función y devolvió C en dos
pruebas sobre `REA-QWEN/work/ota_rootfs/01.00.1400/system_libs/libduml_payload.so`
(AArch64, SHA-256 `014210ed36ee0dbb76958963f453e303230bd9047a3fc55c87c9a38b357ca623`).
La primera usó un post-script Java desde el sandbox de Codex. La segunda usó
un post-script Python desde Paseo con CPython 3.12 y PyGhidra 3.1.0, instalado
desde los paquetes incluidos en Ghidra en un entorno virtual del workspace.

- **Java.** Importar `ghidra.app.decompiler.DecompInterface`, instanciarlo y llamar
  a `openProgram(currentProgram)` antes de `decompileFunction`. El mensaje
  `The class could not be found` de `decompile_chnl.java` apareció después
  de dos errores de compilación, incluido el uso de `Program.getDecompiler()`,
  método ausente en la API. [API de DecompInterface](https://ghidra.re/ghidra_docs/api/ghidra/app/decompiler/DecompInterface.html).
- **Python.** Ejecutar el post-script con Ghidra iniciado por PyGhidra, por
  ejemplo con `support\pyghidraRun.bat --headless`. El lanzador
  `Invoke-GhidraHeadless.cmd` usa el modo Java. Al iniciar PyGhidra, el
  script original llegó al `import PCodeOp` y falló. El nombre de esa clase
  es `PcodeOp` y el script no la usa. El post-script de prueba importó
  `DecompInterface` y usó `currentProgram`. `Program` tampoco tiene un
  método `getDecompileInterface()`. [Guía oficial de PyGhidra](https://github.com/NationalSecurityAgency/ghidra/blob/Ghidra_12.1.4_build/Ghidra/Features/PyGhidra/src/main/py/README.md).

Evidencia en `REA-QWEN/work/ghidra-classpath-verification/`.
`elf-java.log` y `pyghidra-elf-console.txt` registran las pruebas sobre el
ELF. `legacy-launcher-repro.log`, `python-no-runtime.log` y
`pyghidra-console.txt` registran los fallos reproducidos sobre una DLL
sintética. El flujo actual usa el post-script versionado.

## Cadena de herramientas para ELF **AArch64 / arm64** (2026-12-04)

Las `.so`/ELF de las gafas (the third-party framework, firmware) son **AArch64 (ELF64, arm64)**. El
`objdump`/`readelf` GNU de msys64 (`/c/msys64/ucrt64/bin/objdump`) está compilado
**solo para x86_64** y **no desensambla arm64** (`objdump --info` no lista
`aarch64`). Para arm64 usar estas herramientas, todas ya instaladas y en el
`PATH` de usuario (por tanto visibles para los terminales y subagentes de Paseo,
que heredan ese `PATH`):

| Herramienta | Para qué | Ruta / cómo |
|---|---|---|
| **Ghidra 12.1.4** | decompilación (lo pesado) | módulo `AARCH64` + `AARCH64.dwarf` presentes; `scripts/Invoke-GhidraHeadless.cmd` |
| **llvm-objdump 23.1.5** | desensamblado CLI rápido, multi-arquitectura | `C:\msys64\ucrt64\bin\llvm-objdump.exe` (en PATH) |
| **llvm-readelf 23.1.5** | headers, secciones, símbolos | `C:\msys64\ucrt64\bin\llvm-readelf.exe` (en PATH) |
| **readelf** (GNU, msys64) | headers/símbolos (es agnóstico de arquitectura; sí vale) | `/c/msys64/ucrt64/bin/readelf` |
| **capstone 5.0.7** (Python) | desensamblado por script | `python -c "import capstone"` |

**Nota de instalación:** LLVM se instaló con
`pacman -S mingw-w64-ucrt-x86_64-llvm` (paquetes `llvm`, `llvm-libs`,
`llvm-tools` 23.1.5). Como se depositó dentro de `C:\msys64\ucrt64\bin`, que ya
estaba en el `PATH` de usuario, **no hizo falta tocar el PATH ni reiniciar
Paseo**: los procesos que lanza el daemon (incluidos terminales y subagentes)
lo encuentran de inmediato.

**Verificado (2026-12-04)** contra
`captures/full-dump-20261204-160932/blackbox/blackbox/system/the third-party framework/lib/libpluginloader-shim.so`
(ELF64 AArch64): `llvm-objdump -d` desensambla correctamente (`bti c`, `adrp`,
`add`, `b`…) y `llvm-readelf -s --dyn-syms` lista 95 símbolos `FUNC`. La prueba
se repitió **a través de un terminal creado por Paseo** y resolvió
`llvm-objdump`/`llvm-readelf` desde `C:\msys64\ucrt64\bin` sin configuración
extra.

**Regla para agentes/subagentes:** para arm64 usar `llvm-objdump`/`llvm-readelf`
(o capstone) para inspección rápida y **Ghidra** para decompilar; **no** usar el
`objdump` GNU de msys para desensamblar estas `.so` (solo sirve para x86_64).

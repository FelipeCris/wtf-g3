# Salida UTF-8 en PowerShell

## 2026-12-09 — Comparación inicial

- ✅ Confirmado. El diff de `experiment/console-utf8-gemini` (`bb64d23`) respecto de su base común con `main` modifica los 19 scripts del alcance. El punto de partida de `feature/console-utf8-sol` es `9fcca0d`.
- ✅ Confirmado. Los 19 scripts de partida pasan `Parser::ParseFile` en Windows PowerShell 5.1. `framework/install/install-the third-party framework.ps1` es el único que ya tiene BOM. Los caracteres fuera de ASCII están en comentarios.
- 🟡 Pendiente. Adaptar la configuración de consola y logs sobre los scripts vigentes. Para `framework/install/Test-LoaderOnHardware.ps1` el diff se limitará al bloque UTF-8 inicial. Guardar los scripts sin BOM y repetir el parseo.

## 2026-12-09 — Scripts de instalación

- ✅ Confirmado. `framework/install/Test-LoaderOnHardware.ps1` solo incorpora el bloque inicial. El diff conserva sus fases, parámetros, rutas, verificación y reversión actuales.
- ✅ Confirmado. `framework/install/install-the third-party framework.ps1` y `framework/install/uninstall-the third-party framework.ps1` también configuran UTF-8 dentro de sus tres `Start-Job`. Se retiró el BOM preexistente de `install-the third-party framework.ps1` por el formato solicitado.
- ✅ Confirmado. Los tres scripts dan `Parse OK` con Windows PowerShell 5.1.26100.10248. Los bytes son UTF-8 sin BOM y los tokens ejecutables coinciden con el parseo del texto decodificado explícitamente como UTF-8.

## 2026-12-09 — Capture kit y verificación final

- ✅ Confirmado. Los 16 scripts de `capture-kit/` configuran UTF-8 antes de la primera salida. Los 12 jobs de ToolYa repiten la configuración en su proceso y escriben `toolya.log` con `Out-File -Encoding UTF8`.
- ✅ Confirmado. `run-adb-attempt.ps1` y `run-adb-race.ps1` leen `toolya.log` y `toolya.log.err` como UTF-8. `run-adb-attempt.ps1` también lee `adb.log` como UTF-8. Los procesos que generan esos logs conservan sus llamadas vigentes. `capture-kit/set-goggles-driver.ps1` queda fuera del diff.
- ✅ Confirmado. Los 19 archivos pasan `Parser::ParseFile` en Windows PowerShell 5.1.26100.10248, son UTF-8 sin BOM y conservan los mismos tokens ejecutables al decodificarlos explícitamente como UTF-8. Al revertir solo los cambios de codificación, el texto coincide con `9fcca0d` en los 19 scripts.
- ✅ Confirmado. Una prueba independiente con un proceso Python que emitió los bytes `E2 9A A0` reprodujo `ÔÜá` en CP850 y devolvió `⚠` (`U+26A0`) al aplicar el bloque. `$OutputEncoding` tenía un preámbulo de cero bytes.
- 🟡 Pendiente. Validación durante una ejecución con las gafas. Windows PowerShell 5.1 puede interpretar como ANSI los caracteres fuera de ASCII del código fuente sin BOM. En estos scripts se comprobó que están en comentarios.

## Commits

- `0c320bc` — `docs(console): registrar alcance y baseline de UTF-8`
- `71d2098` — `fix(install): configurar salida UTF-8 en PowerShell`
- `1589a06` — `docs(console): registrar validacion de los instaladores`
- `c920332` — `fix(capture-kit): configurar salida y logs UTF-8 en PowerShell`

El commit que contiene la última entrada se identifica con `git log -1 -- docs/temas/CONSOLE_UTF8.md`.

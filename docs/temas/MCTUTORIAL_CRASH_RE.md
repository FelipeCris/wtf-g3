# Crash de `McTutorialState` en el primer arranque de G3

Alcance: análisis estático del firmware `01.00.1600` (build `38460`, `e3t_zv902`) y de capturas ya existentes. La rama `research/mctutorial-crash-re` se actualizó por fast-forward a `main` (`6eef3a2`).

## 1. Qué falla en `runStateMachine()+48`

✅ El tombstone registra `SIGSEGV/SEGV_MAPERR` en `0x74`, con `x0=0x74`. En la copia de `libapp_util.so`, `Manager::runStateMachine()` empieza en `0x1b9d64`. El prólogo guarda `this` en `x19`. En `0x1b9d8c` carga `x0=[x19+0x38]` y en `0x1b9d90` comprueba si es cero. La instrucción que falla, `0x1b9d94: ldr x8,[x0]`, intenta leer la tabla virtual del objeto apuntado por ese miembro. La llamada virtual del slot `+0x10` viene después (`0x1b9d98–0x1b9d9c`).

❌ La lectura «puntero base cero más campo `+0x74`» queda descartada para este PC. `0x74` es el valor del puntero usado como base. Un cero en el miembro tomaría la rama de error de `0x1b9e24`. Queda por determinar cómo llegó el miembro a ese valor bajo.

✅ El frame `libduml_osal.so+0x7020` coincide con la llamada indirecta al callback de un temporizador OSAL. En `0x701c` carga juntos el callback y su argumento. Se conserva la correlación entre el PC del tombstone y el ELF a partir de los offsets y símbolos disponibles.

Evidencia: `captures/tombstone_panel_firstboot_20261210_extracto.txt` y `captures/full-dump-20261204-160932/system/lib64/` (`libapp_util.so`, Build ID `5b81dfd351ae6198136843356b7ce36b`; `libduml_osal.so`, Build ID `8eab984f83c0cb1ab2b76af35bfd2ef2`). El desensamblado se obtuvo con LLVM del NDK r25c sobre copias locales ignoradas.

## Commits

| Hash | Asunto |
| --- | --- |

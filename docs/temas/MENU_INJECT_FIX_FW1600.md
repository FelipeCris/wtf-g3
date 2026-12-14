# `menu-inject` en Goggles 3 con fw 01.00.1600

- 🟡 En la prueba en gafas reportada para la build 38460, el último mensaje fue `late vtable patch done`. No apareció la fila WTF-G3 y el crash-guard contó dos caídas al arrancar. Está pendiente ubicar cada caída en el flujo de render.
- ✅ El binario `captures/full-dump-20261204-160932/system/lib64/libew_gls.so` tiene build ID `54323da7526004b9e5c3d75d172539e5`. El desensamblado confirma `DataSource` en `menu+584`, `Size`/`At` en `+88`/`+96` y despacho a Postreload en `+480`. El port anterior documenta las relocaciones de MainMenu y la comparación con 1400 en `docs/temas/OPENDJI_FRENTE2_MENU_INJECT.md`, H1–H16.
- ✅ El contrato PLFC1 pasa en el checkout inicial. El GCC MinGW de Windows rechaza `-rdynamic` en `test_host.sh`; la prueba C requiere un compilador y entorno compatibles.
- ✅ `test_host.sh` pasa con el GCC de WSL Ubuntu en la revisión inicial. La regresión nueva que exige que Reload devuelva el vtable original al data source falla allí antes del fix (`ds.vmt == ds_vmt`).
- ✅ El flujo stock `MxMenuDefinitionMenu_LoadMenuDataSource` (`0x7ac750`), `MxBindableMenuController_PopUp` (`0x777684`) y `OnSetDataSource` (`0x76cd90`) crea el data source, lo asigna y despacha el Reload virtual. El vtable `__vmt_MxMenuDefinitionabstractMenuDataSource` en `0x6c222d0` mide 128 B (dynsym) y tiene `Size`/`At` en `0x7ad638`/`0x7ad640` (relocaciones). `wrap_ds_g3` lee 256 B y deja instalado el reemplazo después del Reload.
- ✅ `EwNewObjectIndirect` (`libewrte_gfx_soft.11.00.so` en el mismo volcado, `0xfac8`) reserva y registra el objeto, antepone un enlace de gestión y ejecuta `__Init`. `MxBindableMenuItemData_CreateCopy` (`0x76fd6c`) copia campos sobre una asignación nueva. La versión anterior copiaba también la cabecera y conservaba los outlet refs y metadatos de otra fila en memoria estática. El proveedor MainMenu (`0x7cf150`) crea la vista `DuThemedControlsIconTextMenuItem` y su inicializador (`0x7cf304` → `0x772c60`) espera un `MxBindableMenuItemActionValue` para sacar el slot. Eso permite construir una fila nativa independiente de una plantilla.
- 🟡 Los tamaños y la construcción anterior prueban defectos del mod. La lectura fuera de la tabla cae dentro de la misma página del ELF stock, así que por sí sola no demuestra un fallo de página. El log reportado carece de marcador de entrada a Reload y de backtrace correlacionado. La causa de las dos caídas sigue abierta.
- ✅ La ruta habilitada por la entrada 38460 verifica `Size`/`At`, tamaños de objeto y clases concretas. Con un proveedor confirmado, construye la fila y su acción con `EwNewObjectIndirect` y comparte como nativos los `XString`. Solo sustituye el slot Reload en MainMenu y solo cambia el vtable del data source durante el Reload stock. Ante un mismatch deshabilita la inserción y deja el Reload nativo a cargo del menú.
- ✅ `test_host.sh` vuelve a pasar con GCC de WSL. La prueba de fw1600 cubre restauración tras dos recargas, fila sin plantilla, orden de las filas stock, llamadas stock, data source nulo, error de cadena y proveedor incompatible. `test_contract.py` pasa con nueve exports y el build NDK r25c API 28 con `-Werror` genera un ELF64 DYN AArch64 que exporta `wtfg3_mod_entry` y las dos entradas `natartos_mod_*`.
- ✅ La revisión final registra el primer `Size` extendido y diferencia el rechazo de slots del rechazo de tamaños. `test_host.sh`, una segunda ejecución host con AddressSanitizer y UndefinedBehaviorSanitizer y `test_contract.py` pasan. Ambas variantes compilan con `-Werror`. La operación atómica de fw1600 se mantiene dentro de su función para conservar los imports de ambas variantes verificados en `docs/temas/THIRD-PARTY_VIA_B_MENU_INJECT.md`.
- ✅ Artefacto local ignorado `framework/mods/build/mod_menu_inject.so`, SHA-256 `59d1628ccf21fc7285eb621c74bfbb63fa33d0220a81f2f428362f86fb3b5a54`.

## Lectura del próximo log en gafas

En un Reload que consume la fila, `/data/local/tmp/wtfg3/menu-inject.log` debería mostrar esta secuencia. El orden entre `fw1600 Reload slot patched (55)` y la primera entrada al hook puede variar porque la instalación y la UI corren en hilos distintos.

```text
fw1600 Reload slot patched (55)
late vtable patch done
fw1600 Reload hook entered
fw1600 data source located
fw1600 construct action
fw1600 construct item
fw1600 construct title and subtitle
fw1600 item ready
fw1600 data source wrapped
fw1600 call stock Reload
fw1600 wrapped Size=0x…
fw1600 item supplied at index 0
fw1600 data source restored
fw1600 item inserted by stock Reload
fw1600 stock Reload returned
```

- 🟡 Si se instaló el slot y al abrir el sidebar no aparece `Reload hook entered`, queda por identificar la clase y el despacho que usa ese menú en la unidad.
- 🟡 Si la traza acaba en `call stock Reload` o `wrapped Size`, el último hito delimita el tramo stock anterior a consumir el ítem. Si acaba en `item supplied`, la fila se entregó a `AddItemFromData` y falta correlacionar la caída con el backtrace.
- ✅ `skip injection: no data source` conserva el Reload nativo y permite otro intento en la siguiente recarga. `disabled` identifica un motivo de rechazo y mantiene la inserción desactivada para el resto del proceso.
- 🟡 `item inserted by stock Reload` registra que el consumidor pidió la fila y que Reload regresó. La aparición de WTF-G3, su acción al pulsarla y la estabilidad tras abrir y cerrar varias veces dependen de la próxima prueba en gafas.

## Commits

| Hash | Asunto |
| --- | --- |
| `2250c40` | `docs(menu-inject): record fw1600 failure and static baseline` |
| `272f7cc` | `test(menu-inject): reproduce fw1600 data source wrapper lifetime` |
| `21725b0` | `fix(menu-inject): scope fw1600 Reload wrapper and allocate native EW rows` |
| `ef2d2f1` | `fix(menu-inject): complete fw1600 render trace and verify loader ABI` |

# Tarjeta WTF-G3 Analog en Status → Switch

Rama `feature/analog-source-entry-sol`. DJI Goggles 3 `e3t_zv902`, firmware
`01.00.1600`, build `38460`. Alcance de esta fase: tarjeta y diagnóstico de
selección en el selector nativo.

## Verificación del binario

✅ El `libew_gls.so` de
`captures/full-dump-20261204-160932/system/lib64/` tiene SHA-256
`3021cebd64993711a922647afed2b0694c74db0004bef6a7e3e8804cfb9cff61` y Build ID
`54323da7526004b9e5c3d75d172539e5`. El runtime EW del mismo directorio tiene
Build ID `f1662405458f0826d78484cade290068`. Comprobación con LLVM del NDK r25c.

| Dirección de la referencia | Original | Motivo |
|---|---|---|
| `0x6c94f10`, VMT interna [10] | `0x908410` | `Done` libera el lock de la tarjeta con la vida del data source. |
| `0x6c94f18`, VMT interna [11] | `0x908570` | `Size` lee `lut_count` en `+0x26c`; solo anuncia la tarjeta después de crearla y fijarla. |
| `0x6c94f20`, VMT interna [12] | `0x908598` | `At` lee `lut[13]` en `+0x238`; compara el índice como unsigned y llega a `EwPanic` para valores fuera de la tabla. |
| `0x6cc0a40`, GOT | `0x906d90` | El setter se copia al `XRef` del grupo en `0x9078f8`. La selección custom se intercepta antes de que se grabe en `+0x234`. |
| `0x6cc0a68`, GOT | `0x9070dc` | El diálogo obtiene este callback en `0x906ebc`. El commit solo puede delegar con un índice stock válido. |
| `0x6cc0a38`, GOT | `0x906e34` | Getter stock del índice en `+0x230`, comprobado para validar el enlace del grupo. |
| `0x6c94cd8`, VMT externa [12] | `0x907958` | `At(0)` devuelve el grupo nativo tipo 22. Permite comprobar el `XRef` real antes de anunciar la tarjeta en la lista interna, incluso si el selector estaba abriéndose al instalar el mod. |

✅ `llvm-readelf -l/-r/-s` confirma `PT_GNU_RELRO`, las relocaciones
`ABS64` de las VMT y `GLOB_DAT` del setter y del commit. El barrido de
`.text` con `llvm-objdump -d` devolvió cero `b` o `bl` directos hacia
los dos métodos del controlador. `InitializeWithData2` comprueba el retorno
nulo de `At` en `0x7789b8`.

✅ El setter stock distingue actualizaciones internas en `+0x271`. El
commit lee `pending_index` en `+0x234` y el botón en
`MxMessageBoxMessageBox + 0xe38`. Su cancelación vuelve sin leer la LUT.

## Implementación y decisiones

✅ El mod requiere `analog-source-on` al iniciar, propiedades `e3t_zv902` y
`38460`, páginas de 4096 B, los dos Build ID, las direcciones de 33 símbolos,
18 palabras de instrucciones AArch64 y los valores stock en las seis
ubicaciones de parcheo y el GOT del getter. Todos los slots de parcheo deben
pertenecer a `PT_GNU_RELRO` y estar mapeados `r--p` en el proceso. El loader
instala los punteros y la GUI hace las operaciones EW en sus callbacks nativos.

✅ Se abre a escritura cada página RELRO implicada, se vuelve a comprobar el
contenido y se aplica CAS por slot. Si la instalación falla, se revierten los
valores escritos por el mod con CAS y se intenta restaurar solo lectura en cada
página. La tarjeta se habilita después del cierre satisfactorio de todas las
páginas. El binario lleva `NODELETE` porque EW puede copiar un callback durante
la transacción y conservarlo en un `XRef`, incluso al deshacer el GOT.

✅ `MxBindableAbstractMenu_Reload` despacha el `At` externo por su VMT
en `0x76cfac`. La tarjeta solo se ofrece si el grupo tipo 22 usa el setter
del mod en el `XRef` real (`RadioGroupValue +40`) y apunta a la instancia
interna esperada (`+32`). Esto cubre una apertura que coincida con el parcheo.
`Size` llama a la fábrica `0x7ad848` con `type=23`, valor
`MxBindableMenuItemIndexedImageValue` y el icono de vídeo de álbum del
firmware (`DuImageAlbumVideoIconBitmap`). Se fija la tarjeta al crearla y se
libera su lock en `Done`. Un cambio inesperado de cantidad retira la tarjeta
anunciada y reserva su índice anterior mientras exista el contexto para evitar
que un clic atrasado se convierta en una selección de aeronave.

✅ El clic custom abre el mismo tipo de diálogo nativo mediante
`MxMessageBoxCommon_MessageBox @ 0x759574` con un `XSlot` propio. Confirmar
o cancelar produce una entrada diagnóstica. El índice custom nunca se
escribe en `pending_index`; el getter, la selección de radio y la
confirmación de aeronaves siguen gestionados por stock. No se activa
el receptor analógico ni se cambia el dispositivo actual al confirmar la
tarjeta. El log del hilo GUI usa envíos no bloqueantes a un hilo de escritura.

## Build y pruebas

✅ `sh framework/mods/mods/analog-source/build.sh` compiló con NDK **r25c**
a API **28** con `-DWTF-G3_LOADER -Wall -Wextra -Werror`. `llvm-readelf`
confirmó ELF AArch64, dependencias Bionic `libc.so` y `libdl.so`, flag
`NODELETE` y exportación `wtfg3_mod_entry`.

✅ `sh framework/mods/mods/analog-source/test_host.sh` pasó en Ubuntu WSL con
**ASan y UBSan**. Cubre counts e índices negativos, vacío, límite 13,
índice custom obsoleto, validación de commit, notas GNU truncadas, duplicadas o
con Build ID incorrecto y 13 escenarios de transacción. Los seis fallos de
validación inicial prueban cero llamadas a protección y cero escrituras. Las
pruebas de CAS y permisos verifican rollback y restauración a solo lectura
en el caso recuperable.

## Próximo arranque autorizado en gafas

🟡 Pendientes de validación física: render y foco de la tarjeta, confirmación
y cancelación, selección de una aeronave stock y serie de aperturas/cierres
para comprobar estabilidad y liberación de locks. La prueba host no verifica
el comportamiento de EW en las gafas.

En `/data/local/tmp/wtfg3/analog-source.log` se espera esta secuencia con el
flag activo y el firmware admitido:

```text
gate: build-id verified libew_gls.so
gate: build-id verified libewrte_gfx_soft.11.00.so
gate: stock symbols verified
gate: stock layout and getter GOT verified
relro: RW page=... errno=0
relro: slot-installed ...
relro: RO page=... errno=0
ready: six slots installed, RELRO restored; waiting for Status > Switch
switch: native type 22 and outlet verified
switch: native type 23 locked stock=N
switch: At served WTF-G3 Analog index=N
selection: opening WTF-G3 Analog confirmation
selection: WTF-G3 Analog confirmed (diagnostic)
switch: Done unlocked WTF-G3 Analog
```

El último mensaje depende de cuándo EW recolecta el data source. Cancelar
registra `selection: WTF-G3 Analog cancelled`. Sin flag se registra
`disabled: opt-in flag absent`. Un fallo de admisión registra el detalle
`gate:` o `relro:`, seguido de `disabled: selector feature inactive for this
process`. Ante una modificación concurrente o un fallo de permisos durante la
instalación, `slot-restored` confirma la reversión de cada slot y
`rollback-*` identifica cualquier parte que el proceso no pudo restaurar.

## Commits

| Hash | Asunto |
|---|---|
| `fb773d2` | `docs(analog-source): verify stock selector offsets for G3 build 38460` |
| `eb577e5` | `feat(analog-source): add guarded G3 source card to the native selector` |
| `2480da3` | `test(analog-source): cover LUT bounds, Build ID and RELRO rollback` |

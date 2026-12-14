# RE de submenús on-demand en `libew_gls.so` (Goggles 3 `01.00.1600`) para inyección estable de filas

> **Tipo:** ingeniería inversa estática (solo análisis y documentación; **no** modifica código ni toca hardware).  
> **Dispositivo / firmware:** DJI Goggles 3 (`e3t_zv902`), Android 9 API 28, fw `01.00.1600`, build incremental `38460`.  
> **Rama / entregable:** `research/submenu-injection-re` · `docs/temas/SUBMENU_INJECTION_RE.md`.  
> **Estado global:** `✅` análisis estático completado en `libew_gls.so` (`38460`); `🟡` validación en hardware pendiente (no ejecutada).  
> **Certeza:** `✅ Confirmado` (símbolo/offset/evidencia en binario) · `🟡 Hipótesis/Parcial` · `❌ Descartado`.

---

## 0. TL;DR — Conclusión ejecutiva

1. **Submenú candidato principal (`✅ Confirmado`):** **`DuStatusMenuUavSwitchMenu`** (`__vmt_DuStatusMenuUavSwitchMenu @ 0x6c94a40`, 568 B, instancia 5640 B) — es el submenú **Switch / Lista de dispositivos (UAV)** de nivel 3, accesible en **Main Menu → Status → Switch**.
   - **Instanciación 100 % on-demand (`✅ Confirmado`):** solo tiene **2 xrefs** en todo `libew_gls.so` (su propio `__Init @ 0x9077c8` y `DuStatusMenuUavSwitchDataSource_onPopUpUavSwitchMenu @ 0x9060d0`). Nunca se instancia durante el boot ni por cápsulas automáticas; se crea fresco vía `EwNewObjectIndirect` únicamente cuando el usuario pulsa el botón **Switch** dentro de Status.
   - **Siempre accesible (`✅ Confirmado`):** `Status` existe en los 11 árboles de menú UAV (incluido `UavInvalidUavMenuTree_DefineMenu`, sin dron conectado) y `DuStatusMenuUavSwitchButton` está embebido permanentemente en `DuStatusMenuStatusMenu + 6120`.
   - **Mismo ABI de menú que `MainMenu` (`✅ Confirmado`):** hereda `DuThemedControlsLevel3Menu → DuThemedControlsMenu → MxBindableMenu → MxBindableAbstractMenu`; usa exactamente **slot 55 (`+440`) = `MxBindableAbstractMenu_Reload @ 0x76cf30`**, `DS_OFFSET = +584` y `MENU_PROVIDER_OFFSET = +592`.
   - **Hallazgo crítico sobre su `ItemProvider` (`✅ Confirmado`):** `DuStatusMenuUavSwitchMenu__Init` sobreescribe `menu + 592` con `DuStatusMenugUavSwitchItemProvider`, cuyo `NewItem @ 0x9087a4` **solo** reconoce `type == 22` (radio-group) y `type == 23` (indexed-image); cualquier otro `type` cae en el abstracto `MxBindableMenuItem`. Para inyectar una fila accionable nativa (`type = 18` → `DuThemedControlsActionMenuItem` con `MxBindableMenuItemActionValue`), el hook `Reload` debe envolver **temporalmente durante la llamada** tanto el data source (`menu + 584`) como el puntero `menu + 592` (delegando `type == 18` a `DuThemedControlsMenuItemProvider_NewItem @ 0x7cda34`), restaurando ambos antes de retornar (0 punteros envueltos persistentes para el GC).
2. **Alternativa #2 sin swap de `ItemProvider` (`✅ Confirmado`):** **`DuThemedControlsAboutLeve3Menu`** (`__vmt_DuThemedControlsAboutLeve3Menu @ 0x6c36b80`, 568 B) — on-demand (Settings → About), VMT propia en página aislada (`0x6c36000`), `Reload` propio (`@ 0x7da08c`), usa `DuThemedControlsMenuItemProvider` (`type = 18` directo sin tocar `+592`) y `MxMenuDefinitionabstractMenuDataSource @ 0x6c222d0`. Limitación: **no está presente en `UavInvalidUavMenuTree_DefineMenu`** (sí en los 10 perfiles UAV concretos).
3. **Alternativa #3 a 1 clic del menú principal (`✅ Confirmado`):** **`DuStatusMenuStatusMenu`** (`__vmt_DuStatusMenuStatusMenu @ 0x6c945f8`, 584 B) — on-demand (Main Menu → Status, 2 xrefs), presente incluso en `UavInvalid`, pero hereda de `MxBindableVerticalListMenu` (lista virtualizada con `OnLoadItem` diferido tras `Reload`: el wrapper del data source no puede ser *scoped* al `Reload` y exige `type = 11` + `MxBindableMenuItemIndexedImageWithSubMenuLabelValue` de 104 B).
4. **Descartado clave en G3 (`❌ Descartado`):** **`DuThemedControlsMoreMenu`** (`@ 0x6c37620`) — aunque aparece en los `DefineMenu`, en Goggles 3 **`ZV902Glasses_HasMoreEntry @ 0x710f54` devuelve `0` (`mov w0, wzr; ret`)**, ocultando la entrada "More" en runtime.
5. **Matiz importante sobre `DuThemedControlsMainMenu` (`✅ Confirmado`):** `MainMenu` tampoco está embebido estáticamente en `DuFPVApplication` ni `DuDrawerContainer`, pero sufre **4 factores de fragilidad reales** frente a `DuStatusMenuUavSwitchMenu`: (a) invocación temprana/automática vía `DuFPVApplication_capsulePopUpMainMenu @ 0x85a0a8`, (b) página RELRO caliente `0x6c2d000` compartida con 8 VMTs troncales (`Level2Menu`, `Level3Menu`, `SelectorList`, etc.), (c) data source compartido `MxMenuDefinitionabstractMenuDataSource` sujeto a recargas asíncronas `dataSourceUpdated` en boot, y (d) radio de daño = 100 % del árbol de menús DJI.

---

## 1. Evidencia y verificación de build `✅ Confirmado`

| Artefacto | Ruta local (solo lectura) | Evidencia verificada |
|---|---|---|
| `build.prop` | `captures/full-dump-20261204-160932/system/build.prop` | `ro.product.device=e3t_zv902`, `ro.build.version.incremental=38460`, `ro.build.display.id=e3t_zv902-userdebug 9 PD1A.180720.031 38460 test-keys` |
| `libew_gls.so` | `captures/full-dump-20261204-160932/system/lib64/libew_gls.so` | ELF64 DYN AArch64 · SHA-256 `3021cebd64993711a922647afed2b0694c74db0004bef6a7e3e8804cfb9cff61` · GNU Build ID `54323da7526004b9e5c3d75d172539e5` |
| Layout ELF | `llvm-readelf -S -l` | `.text` VA `0x624948` (off `0x40c948`, 3.43 MB) · `.rodata` VA `0x969300` (off `0x751300`) · `.data.rel.ro` VA `0x6b22ae0` (off `0x6902ae0`, 1.59 MB, dentro de `GNU_RELRO` `0x6b22ad0..0x6ce0000`) · `.got` VA `0x6ca8d20..0x6cc3728` · 40 435 símbolos definidos (`1 965` VMTs `__vmt_*`) · 101 394 relocations |
| Herramientas | NDK r25c + Python 3.12 | `llvm-readelf`, `llvm-objdump` (AArch64), scripts read-only en scratch para reconstrucción completa del árbol de herencia `vmt[+16]`, mapa de slots `R_AARCH64_ABS64`/`RELATIVE`, xrefs `ADRP+LDR` en `.text` hacia `.got`, y callers `B/BL` hacia `.plt` |

Antecedentes de contexto revisados (sin modificarlos): `docs/temas/OPENDJI_FRENTE2_MENU_INJECT.md`, `docs/temas/RE_PLUGIN_GOGGLES_UI.md`, `docs/temas/THIRD-PARTY_VIA_B_MENU_INJECT.md`, `framework/mods/mods/menu-inject/menu_inject.c`.

---

## 2. Taxonomía completa de menús y data sources en `libew_gls.so` `✅ Confirmado`

Reconstruida recorriendo el puntero ancestro `vmt[+16]` (`EW_VMT_ANCESTOR = 2`) en las 1 965 VMTs exportadas.

### 2.1 Subárbol `MxBindableAbstractMenu` (`@ 0x6b3f518`, 512 B)

```text
__vmt_MxBindableAbstractMenu @ 0x6b3f518 (512B)
├── __vmt_MxBindableMenu @ 0x6b3fac8 (568B)
│   ├── __vmt_DuThemedControlsMenu @ 0x6c2b100 (568B)       [ItemProvider: DuThemedControlsgMenuItemProvider]
│   │   ├── __vmt_DuThemedControlsMainMenu @ 0x6c2d7f0      [sobrescribe +592 -> MainMenuItemProvider]
│   │   ├── __vmt_DuThemedControlsMoreMenu @ 0x6c37620      [deshabilitado en G3: ZV902Glasses_HasMoreEntry=0]
│   │   ├── __vmt_DuThemedControlsLevel2Menu @ 0x6c2da28    [genérico L2: Settings, Camera, Display, ...]
│   │   ├── __vmt_DuThemedControlsLevel3Menu @ 0x6c2dc60    [genérico L3]
│   │   │   ├── __vmt_DuStatusMenuUavSwitchMenu @ 0x6c94a40 [★ CANDIDATO #1: Switch / Lista UAV, +592 propio]
│   │   │   ├── __vmt_DuThemedControlsAboutLeve3Menu @ 0x6c36b80 [★ CANDIDATO #2: About L3, +592 estándar]
│   │   │   └── __vmt_DuTransmissionMenuMenu @ 0x6c853b0    [Transmission L3; ausente en UavInvalid/Wa233/Wa140]
│   │   ├── __vmt_DuStorageManagementFormatSDMenu @ 0x6c73f68 [Format SD; flujo Present custom]
│   │   ├── __vmt_DuThemedControlsSelectorList @ 0x6c2d348
│   │   └── __vmt_DuThemedControlsInViewMenuSelectorList @ 0x6c313a8
│   ├── __vmt_MxBindableInViewMenu @ 0x6b45320 (568B)       [WIFI, Language, FancyMode, MCSettings, MCTutorial]
│   └── __vmt_MxBindableVerticalListMenu @ 0x6b44300 (584B) [lista virtualizada CoreVerticalList en +5520]
│       └── __vmt_DuThemedControlsVerticalListMenu @ 0x6c2ed80
│           └── __vmt_DuThemedControlsLevel2VerticalListMenu @ 0x6c2efc8
│               └── __vmt_DuStatusMenuStatusMenu @ 0x6c945f8 [★ CANDIDATO #3: Status L2, 1 clic desde Main]
├── __vmt_MxBindablePickerMenu @ 0x6b47198 (512B)
└── __vmt_MxBindableToolbar @ 0x6b417a8 (528B)
```

### 2.2 Subárbol `MxBindableAbstractMenuDataSource` (`@ 0x6b3f718`, 128 B)

Data sources relevantes para submenús candidatos:

| Clase `__vmt_*` | VA VMT | Instancia | Slot 11 `Size` (`+88`) | Slot 12 `At` (`+96`) | Menú consumidor |
|---|---:|---:|---|---|---|
| `MxMenuDefinitionabstractMenuDataSource` | `0x6c222d0` | 112 B | `0x7ad638` | `0x7ad640` | Todos los `MxMenuDefinitionMenuTree` (`Main`, `Level2`, `Level3`, `About`, `Transmission`) |
| **`DuStatusMenuUavSwitchSpecialMenuDataSource`** | **`0x6c94c78`** | **272 B** | **`0x71b624`** (const `1`) | **`0x907958`** (`EwPanic` si `i!=0`) | **`DuStatusMenuUavSwitchMenu`** (capa externa) |
| **`DuStatusMenuUavSwitchItemMenuDataSource`** | **`0x6c94ec0`** | **4152 B** | **`0x908570`** (`gDS+620`) | **`0x908598`** (LUT UAV, máx 13) | **`DuStatusMenuUavSwitchMenu`** (capa interna RadioGroup) |
| `DuStatusMenuStatusMenuDataSource` | `0x6c94548` | 232 B | `0x905764` | `0x905868` | `DuStatusMenuStatusMenu` |
| `DuMenuItemsDataSourceProductSwitchRadioGroup` | `0x6c9b790` | 432 B | `0x71cba4` (const `2`) | `0x93dfb4` | Ítem radio-group en `DuMenuItemsItemCollection` (no es menú propio) |

---

## 3. Análisis de ciclo de vida: ¿cuándo se instancia cada menú? `✅ Confirmado`

### 3.1 Qué ocurre en el arranque (`DuFPVApplication_subInit @ 0x859034`)

El desensamblado completo de `ZV902Application_Init @ 0x8fbc84` → `DuFPVApplication_subInit @ 0x859034` y `DuDrawerContainer__Init @ 0x8d83f8` confirma:

- En boot se inicializan los *auto-objects* singleton (`EwGetAutoObject` → `MxContainerObjectList_Add`): `DeviceAllgDeviceAll`, `DuStategMachine`, `MxNotificationgCenter`, `MxBindablegMenuController`, `DuUAVg`, `MxMenuDefinitiong`, `DuStatusMenugUavSwitchDataSource` (`@ 0x85941c`), etc., y `ZV902Application_registerSupportedUAVs @ 0x8fbe08` registra los 11 UAV + `UavInvalid` y dispara `DuStatusMenuUavSwitchDataSource_ConfigLUT @ 0x907554`.
- `DuDrawerContainer__Init @ 0x8d83f8` solo embebe `DuQuickBarOSDBar` (top drawer) y `DuCameraParametersPageDialog` (bottom drawer); **no** embebe ningún `MxBindableMenu`.
- **Ningún menú `MxBindableMenu` se instancia durante `DuFPVApplication_subInit`.**

### 3.2 Por qué `DuThemedControlsMainMenu` sigue siendo inestable frente a un submenú

Aunque `DuThemedControlsMainMenu` se instancia vía `DuUAVUAV__PopUpCurrentUavMenuTree` → `MxMenuDefinitionMenuTree_PopUpMenuById` → `MxBindableMenuController_PopUp @ 0x777684` → `EwNewObjectIndirect`, el análisis estático confirma **4 factores concretos de riesgo/carrera**:

1. **Vector de disparo automático/temprano (`✅ Confirmado`):** `DuUAVUAV__PopUpCurrentUavMenuTree` tiene 3 llamadores en `.text`:
   - `DuFPVApplication_onOk @ 0x85753c` (botón 5D OK)
   - `DuMenuEntranceMenuEntranceLayer_popUpMainMenu @ 0x95b72c` (toque en borde izquierdo)
   - **`DuFPVApplication_capsulePopUpMainMenu @ 0x85a0a8`** (registrado en `DuFPVApplication_subInit @ 0x859fb0`: permite abrir `MainMenu` desde una cápsula de notificación). Además `DuNoviceGuidanceMenuGuidePage_onSwipeRecognize @ 0x7b27b0` invoca `MxBindableMenuController_PopUp` directamente.
2. **Página `GNU_RELRO` caliente (`0x6c2d000`) (`✅ Confirmado`):** el slot 55 de `__vmt_DuThemedControlsMainMenu` (`0x6c2d9a8`) comparte la misma página de 4 KiB con **otras 8 VMTs nucleares de UI**:
   - `__vmt_DuThemedControlsLevel2Menu` (`0x6c2da28`), `__vmt_DuThemedControlsLevel3Menu` (`0x6c2dc60`), `__vmt_DuThemedControlsSelectorList` (`0x6c2d348`), `__vmt_DuThemedControlsSelectorMenuItem`, `__vmt_DuThemedControlsMainMenuItemProvider` (`0x6c2d788`), `__vmt_DuThemedControlsSubTitleActionMenuItem` (`0x6c2cf80`), `__vmt_DuThemedControlsTabMenuItem`.
   - `late_thread` en `menu_inject.c` ejecuta `sys_mprotect(page, 4096, PROT_READ|PROT_WRITE)` desde un pthread secundario mientras el hilo principal de EW arranca. En la ruta legacy (`patch_slot`), además, `mprotect(..., 8192)` abarcaba **dos páginas** (`0x6c2d000..0x6c2efff`).
3. **Data source compartido y recargas asíncronas (`✅ Confirmado`):** `MainMenu` usa `MxMenuDefinitionabstractMenuDataSource @ 0x6c222d0`, clase compartida por todo `MxMenuDefinitionMenuTree`, y `MxBindableAbstractMenu_OnSetDataSource @ 0x76ce30` adjunta un observador (`MxBindableAbstractMenu_dataSourceUpdated @ 0x76cd14`) que vuelve a disparar `Reload` en caliente ante cambios de estado UAV/conexión al inicio.
4. **Radio de daño total + provider rígido (`✅ Confirmado`):** `DuThemedControlsMainMenuItemProvider_NewItem @ 0x7cf150` ignora `type` y siempre crea `DuThemedControlsIconTextMenuItem`; cualquier fallo en `MainMenu` inutiliza el acceso a **todos** los menús stock de las gafas.

### 3.3 Prueba estática de instanciación on-demand de los submenús candidatos

| Candidato | Xrefs totales en `.text` (GOT) | Cadena exacta de instanciación | ¿Se ejecuta en boot? | ¿Presente en `UavInvalid`? |
|---|---:|---|---|---|
| **`DuStatusMenuUavSwitchMenu`** | **2** (`__Init`, `onPopUpUavSwitchMenu`) | Usuario abre Main → **Status** → pulsa `DuStatusMenuUavSwitchButton` (`activateAction @ 0x9061e4`) → `DuStatusMenuUavSwitchDataSource_onPopUpUavSwitchMenu @ 0x9060d0` → `EwNewObjectIndirect(SpecialDS)` → `MxBindableAbstractMenu_PopUp(statusMenu, __vmt_DuStatusMenuUavSwitchMenu, specialDS)` | **❌ No (0 llamadas en boot)** `✅ Confirmado` | **Sí** (`✅ Confirmado`) |
| **`DuThemedControlsAboutLeve3Menu`** | **11** (`__Init` + 10 `Uav*DefineMenu`) | Usuario abre Main → Settings → **About** → `MxMenuDefinitionMenuItem_subMenuAction @ 0x7ad230` → `LoadMenuDataSource` → `MxBindableAbstractMenu_PopUp(..., __vmt_DuThemedControlsAboutLeve3Menu, ds)` | **❌ No (0 llamadas en boot)** `✅ Confirmado` | **No** (ausente en `UavInvalidUavMenuTree_DefineMenu`) `✅ Confirmado` |
| **`DuStatusMenuStatusMenu`** | **2** (`__Init`, `StatusMenuEntryAction`) | Usuario abre Main → **Status** → `DuMenuItemsEntryActions_StatusMenuEntryAction @ 0x92fc20` → `EwNewObjectIndirect(StatusMenuDS)` → `MxBindableAbstractMenu_PopUp(mainMenu, __vmt_DuStatusMenuStatusMenu, ds)` | **❌ No (0 llamadas en boot)** `✅ Confirmado` | **Sí** (`✅ Confirmado`) |
| `DuTransmissionMenuMenu` | 9 (`__Init` + 8 `Uav*DefineMenu`) | Main → Transmission → `subMenuAction` → `MxBindableAbstractMenu_PopUp` | ❌ No | **No** (ausente en `UavInvalid`, `Wa233`, `Wa140`) `✅ Confirmado` |
| `DuThemedControlsMoreMenu` | 12 (`__Init` + 11 `DefineMenu`) | Oculto en G3 (`ZV902Glasses_HasMoreEntry @ 0x710f54` → `0`) | ❌ No | **❌ Deshabilitado en G3** `✅ Confirmado` |

---

## 4. Especificación técnica del candidato principal: `DuStatusMenuUavSwitchMenu`

### 4.1 Identidad, VMT y mapa de slots `✅ Confirmado`

- **Símbolo exportado:** `__vmt_DuStatusMenuUavSwitchMenu` (`OBJECT GLOBAL`, `.data.rel.ro`)
  - **VA:** `0x6c94a40` · **Tamaño VMT:** `568 B` (71 slots) · **Tamaño instancia (`vmt+32`):** `5640 B` · **Magic (`vmt+0`):** `"CLAS"` (`SALC` LE).
  - **Cadena de herencia (`vmt[+16]`):** `DuStatusMenuUavSwitchMenu` → `DuThemedControlsLevel3Menu` (`0x6c2dc60`) → `DuThemedControlsMenu` (`0x6c2b100`) → `MxBindableMenu` (`0x6b3fac8`) → `MxBindableAbstractMenu` (`0x6b3f518`) → `MxViewGroup` → `CoreGroup` → `CoreRectView` → `CoreView` → `XObject`.
  - **Página RELRO del slot 55:** `0x6c94bf8` → página **`0x6c94000`** (aislada de `0x6c2d000` de `MainMenu`/`Level2`/`Level3`).
    > **Nota de rigor (`✅ Confirmado`):** la página `0x6c94000` **sí** comparte espacio con `DuStatusMenuStatusMenu`, `DuStatusMenuUavSwitchDataSource` y `MxTask{Task,TaskQueue,TimeoutTask}` (que existen en boot). Ver §6.2 para la mitigación del `mprotect`.

| Slot | Offset | VA en VMT | Símbolo stock (reloc `ABS64`) | VA función | Rol |
|---:|---:|---:|---|---:|---|
| 2 | `+16` | `0x6c94a50` | `__vmt_DuThemedControlsLevel3Menu` | `0x6c2dc60` | Ancestro (`EwCastObject`) |
| 8 | `+64` | `0x6c94a80` | `DuStatusMenuUavSwitchMenu__Init` | `0x9077c8` | Constructor: llama `Level3Menu__Init`, fija `menu+592 = EwGetAutoObject(DuStatusMenugUavSwitchItemProvider)` |
| 10 | `+80` | `0x6c94a90` | `DuStatusMenuUavSwitchMenu__Done` | `0x90782c` | Destructor |
| **55** | **`+440`** | **`0x6c94bf8`** | **`MxBindableAbstractMenu_Reload`** | **`0x76cf30`** | **Punto de hook principal** |
| 57 | `+456` | `0x6c94c08` | `MxBindableAbstractMenu_Dismiss` | `0x76d5b4` | Cierre del submenú |
| 60 | `+480` | `0x6c94c20` | `MxBindableMenu_Postreload` | `0x76eeac` | Tail-call al final de `Reload` |
| 61 | `+488` | `0x6c94c28` | `MxBindableMenu_PreNewItem` | `0x76d9c0` | Identidad (`mov x0, x1`) |
| 62 | `+496` | `0x6c94c30` | `MxBindableMenu_AddItem` | `0x76f04c` | Añade la vista creada al layout del menú |

Campos clave de la instancia `DuStatusMenuUavSwitchMenu` (heredados de `MxBindableAbstractMenu`):
- **`menu + 584` (`DS_OFFSET`, `73*8`):** puntero al data source (`DuStatusMenuUavSwitchSpecialMenuDataSource`).
- **`menu + 592` (`MENU_PROVIDER_OFFSET`, `74*8`):** puntero al `ItemProvider` (`DuStatusMenugUavSwitchItemProvider`).

### 4.2 Arquitectura de doble data source (hallazgo crítico) `✅ Confirmado`

Al pulsar **Switch** en Status, `DuStatusMenuUavSwitchDataSource_onPopUpUavSwitchMenu @ 0x9060d0` ejecuta:
```c
ds = EwNewObjectIndirect(__vmt_DuStatusMenuUavSwitchSpecialMenuDataSource, 0);
MxBindableAbstractMenu_PopUp(status_menu, __vmt_DuStatusMenuUavSwitchMenu, ds);
```
`MxBindableAbstractMenu_PopUp @ 0x76d388` instancia `DuStatusMenuUavSwitchMenu`, llama `MxBindableAbstractMenu_OnSetDataSource(menu, ds)` (`@ 0x76cd90`) → llama `menu->vmt[55](menu)` (`Reload`).

Dentro de `Reload`, el menú ve una arquitectura de **dos niveles**:

1. **Capa externa — `__vmt_DuStatusMenuUavSwitchSpecialMenuDataSource @ 0x6c94c78`** (VMT 128 B, instancia 272 B, en `menu + 584`):
   - **Slot 11 (`+88`) `Size`:** `DuStatusMenuUavSwitchSpecialMenuDataSource_Size @ 0x71b624` → `orr w0, wzr, #1; ret` (devuelve **siempre `1`**).
   - **Slot 12 (`+96`) `At`:** `DuStatusMenuUavSwitchSpecialMenuDataSource_At @ 0x907958` → si `index == 0`, devuelve `*(ds + 48)` (el `MxBindableMenuItemData` embebido en `ds + 56` con **`type = 22`** y `value = ds + 208`, un `MxBindableMenuItemRadioGroupValue`). **⚠️ Si `index != 0` y `< Size()`, llama a `EwPanic()` (`@ 0x90799c`)!**
   - **Slot 13 (`+104`) `Min`:** `0x710f54` (const `0`).
   - **Slot 14 (`+112`) `Max`:** `0x72df3c` (despacha a virtual `Size`).

2. **Capa interna — `__vmt_DuStatusMenuUavSwitchItemMenuDataSource @ 0x6c94ec0`** (VMT 128 B, instancia 4152 B, apuntado por `RadioGroupValue + 32`):
   - **Slot 11 (`+88`) `Size`:** `DuStatusMenuUavSwitchItemMenuDataSource_Size @ 0x908570` → lee `*(uint32_t*)(gUavSwitchDataSource + 620)` (cantidad de drones en LUT, máx 13).
   - **Slot 12 (`+96`) `At`:** `DuStatusMenuUavSwitchItemMenuDataSource_At @ 0x908598` → lee `LUT[index]` en `gUavSwitchDataSource + 568`, hace `switch` por ID de producto DJI y devuelve el `MxBindableMenuItemData` embebido (`type = 23`, icono + nombre del dron). **⚠️ Si `index >= 13`, llama a `EwPanic()`.**
   - Cuando el usuario pulsa uno de estos ítems radio-group, `MxBindableBaseRadioGroupMenuItem_onActivate @ 0x778588` escribe el índice en el outlet → **`DuStatusMenuUavSwitchDataSource_OnSetToSetUavType @ 0x906d90`** (no virtual) → abre el `MessageBox` de confirmación "Switch drone?" (`onPopMessageBox @ 0x906e3c`) → `onCommit @ 0x9070dc` → `DeviceMiscProductType_OnSetValue`.

### 4.3 `ItemProvider` y tabla de tipos de ítem (`MxBindableMenuItemData + 144`) `✅ Confirmado`

Hallazgo clave al desensamblar ambos providers:

1. **`DuStatusMenuUavSwitchItemProvider_NewItem @ 0x9087a4`** (`__vmt_DuStatusMenuUavSwitchItemProvider @ 0x6c94e48`, slot 11 `+88`):
   ```c
   if (type == 22) return EwNewObjectIndirect(__vmt_DuStatusMenuUavSwitchRadioGroupMenuItem, 0);
   if (type == 23) return EwNewObjectIndirect(__vmt_DuStatusMenuUavSwitchIndexedImageMenuItem, 0);
   return EwNewObjectIndirect(__vmt_MxBindableMenuItem, 0); // ¡abstracto, sin texto ni acción!
   ```
2. **`DuThemedControlsMenuItemProvider_NewItem @ 0x7cda34`** (`__vmt_DuThemedControlsMenuItemProvider @ 0x6c2b080`, slot 11 `+88`; tabla de salto en `.rodata @ 0x1333d20`, 33 entradas `type 0..32`), heredado por `DuThemedControlsLevel2Menu`, `Level3Menu`, `AboutLeve3Menu` y `TransmissionMenu`:

   | `type` (`item+144`) | Clase instanciada por `DuThemedControlsMenuItemProvider_NewItem` | Valor requerido en `item+32` | Uso para inyección |
   |---:|---|---|---|
   | `0` | `DuThemedControlsLabelMenuItem` | Label (no accionable) | **❌ NO usar** (en `MainMenu` funcionaba solo porque `MainMenuItemProvider` ignora `type`) |
   | `2` | `DuThemedControlsSwitchMenuItem` | Bool/Switch | Toggle |
   | `4` | `DuThemedControlsSubMenuMenuItem` | `MxBindableMenuItemActionValue` | Fila con flecha `>` |
   | **`18`** | **`DuThemedControlsActionMenuItem` (`@ 0x6c2bca0`)** | **`MxBindableMenuItemActionValue` (`@ 0x6b3fee0`, 48 B)** | **✅ RECOMENDADO (compatible directo con `menu_inject.c`)** |
   | `19` | `DuThemedControlsIndexedImageActionMenuItem` | `MxBindableMenuItemIndexedImageActionValue` (80 B) | Acción con icono |
   | `31` | `DuThemedControlsSubTitleActionMenuItem` (`@ 0x6c2cf80`) | **`MxBindableMenuItemSubTitleActionValue` (`@ 0x6b46700`)** | **⚠️ NO compatible con `ActionValue` 48 B**: `MxBindableSubTitleActionMenuItem_InitializeWithData @ 0x77ff3c` hace `EwCastObject` a `SubTitleActionValue` y lee `+48` → `NULL` deref si se pasa `ActionValue` |

   Verificación de `type = 18` en `MxBindableActionMenuItem_InitializeWithData @ 0x772c60`:
   - Lee título `XString` en `item + 128` → `OnSetCaption`.
   - Lee cadena auxiliar en `item + 136` → la concatena a `accessibilityName` (`+2240`).
   - Hace `EwCastObject(item + 32, __vmt_MxBindableMenuItemActionValue)` → lee `XSlot {obj, fn}` en `action + 32 / + 40` → llama `vmt[58]` (`MxBindableMenuItem_OnSetOnActivate`).

---

## 5. Candidatos alternativos documentados `✅ Confirmado`

### 5.1 Candidato #2: `DuThemedControlsAboutLeve3Menu` (`@ 0x6c36b80`)

| Propiedad | Valor confirmado (`38460`) |
|---|---|
| VMT / tamaño / instancia | `__vmt_DuThemedControlsAboutLeve3Menu @ 0x6c36b80` · 568 B · inst 5640 B · página `0x6c36000` |
| Slot 55 (`+440`) `Reload` | `DuThemedControlsAboutLeve3Menu_Reload @ 0x7da08c` (llama `MxBindableAbstractMenu_Reload` + fija caption "About") |
| Data source (`+584`) | `MxMenuDefinitionabstractMenuDataSource @ 0x6c222d0` (`Size @ 0x7ad638`, `At @ 0x7ad640`) |
| ItemProvider (`+592`) | `DuThemedControlsgMenuItemProvider` (`__vmt_DuThemedControlsMenuItemProvider @ 0x6c2b080`) — **nativo, sin swap** |
| Cuándo se instancia | On-demand al entrar a **Settings → About** (`MxMenuDefinitionMenuItem_subMenuAction @ 0x7ad230`) |
| Ventaja principal | **Mínima complejidad**: idéntico al `hook_reload_1600` actual cambiando únicamente la VMT objetivo, `reload_va = 0x7da08c`, `vmt_provider_va = 0x6c2b080` y `item->type = 18`. |
| Limitación | **Ausente en `UavInvalidUavMenuTree_DefineMenu`** (presente en los 10 árboles UAV concretos); ruta de navegación más profunda (3 clics). |

### 5.2 Candidato #3: `DuStatusMenuStatusMenu` (`@ 0x6c945f8`)

| Propiedad | Valor confirmado (`38460`) |
|---|---|
| VMT / tamaño / instancia | `__vmt_DuStatusMenuStatusMenu @ 0x6c945f8` · 584 B (73 slots) · inst 8720 B · página `0x6c94000` |
| Herencia | `DuThemedControlsLevel2VerticalListMenu → MxBindableVerticalListMenu → MxBindableMenu` |
| Slot 55 (`+440`) `Reload` | `DuStatusMenuStatusMenu_Reload @ 0x906184` (llama `MxBindableVerticalListMenu_Reload @ 0x779318` → `CoreVerticalList_OnSetNoOfItems` + `InvalidateItems`) |
| Data source (`+584`) | `__vmt_DuStatusMenuStatusMenuDataSource @ 0x6c94548` (inst 232 B) · `Size @ 0x905764` · `At @ 0x905868` |
| ItemProvider (en contenedor) | `DuThemedControlsgListItemProvider` (`__vmt_DuThemedControlsListItemProvider @ 0x6c2f228`, `NewItem @ 0x7d11d8`): `type 6` (`IndexedImageListItem`) y **`type 11` (`DuThemedControlsIndexedImageWithSubMenuLabelListItem`)** |
| Valor accionable nativo (`type 11`) | `__vmt_MxBindableMenuItemIndexedImageWithSubMenuLabelValue @ 0x6b445d0` (104 B), `XSlot` en `+40/+48` (`OnSetAction @ 0x77a1ac`), ejecutado por `MxBindableVerticalListMenu_activateFocusedItem @ 0x779390` |
| Limitación clave | `CoreVerticalList` invoca `MxBindableVerticalListMenu_OnLoadItem @ 0x77989c` (slot 70) **de forma diferida** al pintar/scrollear, *después* de que `Reload` retorna. El wrapper de `ds` no puede restaurarse al salir de `Reload` y debe persistir hasta `Dismiss`/`__Done`, coexistiendo con el GC y con actualizaciones en vivo (`onNotificationUpdate`). |

### 5.3 Otros candidatos evaluados

- **`DuThemedControlsLevel2Menu @ 0x6c2da28` / `DuThemedControlsLevel3Menu @ 0x6c2dc60` (`🟡 Parcial`):** on-demand, presentes en los 11 árboles (incluido `UavInvalid`), `DuThemedControlsMenuItemProvider` nativo (`type = 18`). **Inconvenientes:** comparten la misma página RELRO caliente `0x6c2d000` que `MainMenu` y son genéricos (aparecerían en todos los submenús L2/L3 salvo que se filtre por título/definición de menú).
- **`DuTransmissionMenuMenu @ 0x6c853b0` (`🟡 Parcial`):** VMT dedicada en `0x6c85000`, `DuThemedControlsMenuItemProvider` nativo, pero **ausente en `UavInvalid`, `Wa233` y `Wa140`**.
- **`DuStorageManagementFormatSDMenu @ 0x6c73f68` (`❌ Descartado`):** enterrado bajo Format SD (UX peligrosa junto a formateo) y ciclo `Present` no estándar (`DuThemedControlsMessageBosGlow`).
- **`DuThemedControlsMoreMenu @ 0x6c37620` (`❌ Descartado`):** `ZV902Glasses_HasMoreEntry @ 0x710f54` devuelve `0` en Goggles 3.

---

## 6. Enfoque de inyección recomendado y por qué es más seguro

### 6.1 Arquitectura recomendada sobre `DuStatusMenuUavSwitchMenu` (sin inline hooks)

Se recomienda **Opción 1A (capa externa `SpecialMenuDataSource` + swap temporal de `menu + 592`)** frente a inyectar dentro del `ItemMenuDataSource` interno (que requeriría un inline hook sobre la función no virtual `DuStatusMenuUavSwitchDataSource_OnSetToSetUavType @ 0x906d90` para interceptar el clic y evitar el `MessageBox` "Switch drone?").

**Flujo exacto (100 % en el hilo UI de EW, solo cuando el usuario abre Status → Switch):**

1. **Verificación fail-closed al resolver `libew_gls.so`** (mismo patrón `mi_check_symbols` + Build ID de `menu_inject.c`):
   - Verificar bias común y Build ID `54323da7526004b9e5c3d75d172539e5` contra:
     - `__vmt_DuStatusMenuUavSwitchMenu` (`0x6c94a40`) y sus slots stock `[55]=0x76cf30`, `[57]=0x76d5b4`, `[60]=0x76eeac`
     - `__vmt_DuStatusMenuUavSwitchSpecialMenuDataSource` (`0x6c94c78`) y slots `[11]=0x71b624`, `[12]=0x907958`
     - `__vmt_DuStatusMenuUavSwitchItemProvider` (`0x6c94e48`) y slot `[11]=0x9087a4`
     - `__vmt_DuThemedControlsMenuItemProvider` (`0x6c2b080`), `DuThemedControlsgMenuItemProvider` (`0x6c2b068`), `DuThemedControlsMenuItemProvider_NewItem` (`0x7cda34`)
     - `__vmt_MxBindableMenuItemData` (`0x6b3fd00`, inst `152 B`), `__vmt_MxBindableMenuItemActionValue` (`0x6b3fee0`, inst `48 B`)
     - Runtime EW (`libewrte_gfx_soft.11.00.so`): `EwNewObjectIndirect`, `EwNewStringAnsi`, `EwShareString`, `EwGetAutoObject`.
2. **Parche único de 1 slot en `.data.rel.ro`:**
   - Parchear **únicamente** `__vmt_DuStatusMenuUavSwitchMenu[55]` (`0x6c94bf8`, página `0x6c94000`) mediante CAS atómico (`mprotect(4096, RW)` → CAS → `mprotect(4096, RO)`), tras un margen prudencial post-carga de `libew_gls.so` (p. ej. espera explícita a que EW haya completado `DuFPVApplication_subInit`, ver §6.2).
3. **Ejecución dentro de `hook_reload_uav_switch(void *self)` (hilo UI, on-demand):**
   - Comprobar `*(void ***)self == vmt_uav_switch_menu`, `ds = *(void **)(self + 584)` tiene clase `vmt_special_ds`, y `orig_prov = *(void **)(self + 592)` tiene clase `vmt_uav_switch_provider`.
   - Construir la fila con allocadores EW reales:
     - `action = EwNewObjectIndirect(vmt_action, 0)` → `action[+32] = self`, `action[+40] = menu_action_cb`.
     - `item = EwNewObjectIndirect(vmt_item, 0)` → `item[+32] = action`, `item[+128] = EwShareString(EwNewStringAnsi("WTF-G3"))`, `item[+136] = EwShareString(EwNewStringAnsi("wtfg3"))`, **`*(uint32_t*)(item + 144) = 18`** (`DuThemedControlsActionMenuItem`).
   - **Envolver `ds` (en heap escribible, sin `mprotect`):** copiar los 16 slots de `vmt_special_ds` (con `ancestor[+16] = vmt_special_ds`), reemplazar `[11] Size` → devuelve `2` (1 stock + 1 inyectado) y `[12] At`:
     - Si `index == 0` → devuelve `orig_at(ds, 0)` (todo el bloque stock de drones en radio-group).
     - Si `index == 1` → devuelve `item` (**nunca** reenviar `index != 0` a `orig_at`, que invoca `EwPanic()`).
     - *(Alternativa: `index == 0` → `item` arriba de la lista y `index == 1` → `orig_at(ds, 0)`; ambas evitan pasar `index != 0` al stock `At`.)*
   - **Envolver `menu + 592` (`ItemProvider`, en heap escribible del objeto `self`, sin tocar el singleton global `DuStatusMenugUavSwitchItemProvider`):**
     - `MxBindableAbstractMenu_AddItemFromData` (`@ 0x76d0f0`, `@ 0x76d238`) y `MxBindableBaseRadioGroupMenuItem_InitializeWithData2` (`@ 0x778b34`) solo despachan `[prov]->vmt[11](prov, type, param)` sin `EwCastObject`.
     - Guardar `orig_prov = *(void **)(self + 592)` y asignar `*(void **)(self + 592) = &g_prov_proxy` (un objeto estático de 32 B cuyo `vmt` copia los 13 slots de `vmt_uav_switch_provider` con `ancestor[+16] = vmt_uav_switch_provider` y `[11] NewItem = wrap_new_item`):
       ```c
       static void *wrap_new_item(void *prov, int type, void *param) {
           if (type == 18) {
               void *std_prov = EwGetAutoObject(g_std_prov_desc, g_vmt_std_prov);
               return std_prov_new_item(std_prov, 18, param); // DuThemedControlsActionMenuItem
           }
           return orig_uav_new_item(g_orig_prov, type, param); // types 22 y 23 stock intactos
       }
       ```
   - Llamar al stock `MxBindableAbstractMenu_Reload(self)`.
   - **Restaurar inmediatamente antes de retornar:** `*(void **)(self + 592) = orig_prov` y `*(void ***)ds = vmt_special_ds`.
   - **Beneficio adicional (`✅ Confirmado`):** cuando `MxBindableAbstractMenu_OnSetDataSource @ 0x76ce94` comprueba `radioGroupCount == 1 && ds->Size() == 1` justo después de `Reload`, `ds` ya fue restaurado, por lo que `ds->Size()` devuelve `1` y el `preDoPreFocus` stock sobre el dron activo sigue funcionando intacto.

### 6.2 Por qué es más seguro que `DuThemedControlsMainMenu` (y qué riesgo residual queda)

| Dimensión | `DuThemedControlsMainMenu` (actual) | `DuStatusMenuUavSwitchMenu` (recomendado) | Certeza |
|---|---|---|---|
| **Carrera con `Reload` en boot** | Posible: `capsulePopUpMainMenu @ 0x85a0a8` y eventos `dataSourceUpdated` en boot pueden invocar `MainMenu` temprano | **Eliminada:** 0 llamadas en boot; solo existe tras clic explícito en Status → Switch | `✅ Confirmado` |
| **Contención de página RELRO** | Página `0x6c2d000` compartida con `Level2Menu`, `Level3Menu`, `SelectorList`, `MainMenuItemProvider`, etc. | Página `0x6c94000` aislada del núcleo `DuThemedControls*Menu` | `✅ Confirmado` |
| **Contaminación de data source** | `MxMenuDefinitionabstractMenuDataSource` compartido por **todos** los menús declarativos | `DuStatusMenuUavSwitchSpecialMenuDataSource` exclusivo de este submenú (2 xrefs) | `✅ Confirmado` |
| **Radio de daño ante fallo** | Alto: rompe la puerta de entrada a todos los menús DJI | Mínimo: Main Menu, Settings, Camera, Transmission y Status quedan 100 % stock | `✅ Confirmado` |
| **Aislamiento del `ItemProvider`** | N/A (`MainMenuItemProvider` solo permite `IconTextMenuItem`) | Swap solo en el campo heap `self + 592` durante `Reload`; singleton stock intacto | `✅ Confirmado` |
| **Riesgo residual de `mprotect` en boot (`🟡 Hipótesis`)** | `late_thread` hace `mprotect` en `0x6c2d000` apenas detecta `libew_gls.so` (~250 ms) | La página `0x6c94000` aún aloja `MxTask*` y `DuStatusMenuUavSwitchDataSource` (activos en boot); aunque nunca escriben en `.data.rel.ro`, un `mprotect` prematuro desde otro hilo antes de estabilizar EW sigue siendo innecesario. **Mitigación:** diferir el parche de `vmt[55]` unos segundos tras resolver símbolos (o comprobar que `DuStatusMenugUavSwitchDataSource` ya fue inicializado vía `EwGetAutoObject` / estado estable) y limitar `mprotect` exactamente a `4096 B` con CAS atómico. | `🟡 Hipótesis` (requiere verificación en HW) |

> **Comparación rápida con Candidato #2 (`DuThemedControlsAboutLeve3Menu`):** si se busca el **prototipo mínimo más rápido** (cambios de ~15 líneas sobre `menu_inject.c` sin swap de `ItemProvider`), `AboutLeve3Menu` (`0x6c36b80`, página `0x6c36000`) es una prueba A/B excelente para validar si el crash venía de `MainMenu` o del propio `mprotect` de `late_thread`; pero para producto final (disponible incluso sin dron emparejado y semánticamente ubicado en la lista de dispositivos/fuentes), **`DuStatusMenuUavSwitchMenu`** es superior.

---

## 7. Qué faltaría para implementarlo (pendientes fuera de este análisis)

1. **Verificación de geometría/layout en hardware (`🟡 Hipótesis`):** `DuStatusMenuUavSwitchRadioGroupMenuItem` mide `678×162 px` (`@ 0x908900`) mientras que `DuThemedControlsActionMenuItem` toma su rectángulo del tema `MxThemeTheme__GetRect(1011)` (`@ 0x7d740c`). Al ser `DuStatusMenuUavSwitchMenu` un `MxBindableMenu` con `CoreOutline`, las alturas mixtas son soportadas por el layout vertical, pero conviene verificar visualmente en gafas que el foco 5D, el scroll y el ancho de `DuThemedControlsActionMenuItem` encajen limpiamente dentro de `DuStatusMenuUavSwitchMenu` (y evaluar si queda mejor en índice `0` arriba o al final en índice `1`).
2. **Validación de `EwGetAutoObject(DuThemedControlsgMenuItemProvider, __vmt_DuThemedControlsMenuItemProvider)` en el hilo UI (`🟡 Hipótesis`):** confirmar en runtime que `DuThemedControlsgMenuItemProvider` (`@ 0x6c2b068`) ya existe (lo instancia `DuThemedControlsMenu__Init @ 0x7cd970` la primera vez que se abre cualquier `MainMenu`/`Level2`/`Level3`, garantizado antes de poder llegar a Status → Switch) y que `DuThemedControlsMenuItemProvider_NewItem(std_prov, 18, param)` retorna un `DuThemedControlsActionMenuItem` válido con el tema activo.
3. **Actualización de contrato y tests host:** añadir los símbolos de `DuStatusMenuUavSwitchMenu` (y opcionalmente `AboutLeve3Menu`) a `framework/mods/mods/menu-inject/menu-inject.conf`, ampliar `test_menu_inject.c` con el wrapper dual (`ds` + `provider` en `self + 592`) y la aserción negativa de que nunca se llama `orig_at(ds, index != 0)` (`EwPanic` guard), y portar los offsets a fw `01.00.1400` (`32055`) si se desea soporte dual.
4. **Prueba diagnóstica en hardware (cuando se autorice):** confirmar en `menu-inject.log` ausencia de crashes en boot, entrada al hook solo al abrir **Status → Switch**, aparición de la fila **WTF-G3** y escritura de `menu.cmd` al pulsar OK.

---

## 8. Commits

| Repo | Hash | Asunto |
|---|---|---|
| `visualRea` (`research/submenu-injection-re`) | `c8669f7` | `docs(re): analisis estatico de submenus on-demand en libew_gls.so (fw 01.00.1600)` |

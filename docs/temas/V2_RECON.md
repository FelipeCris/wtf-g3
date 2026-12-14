# V2_RECON — ¿Proceso profundo de RE en las DJI FPV Goggles V2?

> **Frente nuevo (2026-12-11).** Pregunta de Felipe: ¿se puede hacer en las **Goggles V2**
> (obsoletas) el mismo proceso profundo que montamos para las G3, para habilitar lo que DJI
> dejó olvidado? Objetivo amplio: analógico/FPV, ajustes/UI ocultos, compatibilidad de drones;
> empezar **explorando**.
>
> **Restricción dura del usuario:** las V2 son su **único par bueno**; lo necesita funcionando.
> ⇒ **Nada de reflash / fastboot / fusibles** hasta tener una unidad de sacrificio.
>
> **Plataforma distinta a la G3.** Ningún hallazgo concreto de G3 (Exynos 9810, Sparrow2,
> símbolos `wtfg3_`, compositor, loader analógico) se asume válido para V2 hasta probarlo.
>
> Rigor: `✅` evidencia/ruta · `🟡` hipótesis/fuente secundaria · `❌` descartado.

## 0. Estado del frente
- **Fase 0 (reconocimiento de escritorio, 0 riesgo, sin hardware): EN CURSO.**
- Hallazgo mayor: la V2 **ya tiene un ecosistema de root/RE abierto y maduro** de la comunidad
  (**fpv-wtf**). El "proceso profundo" que en G3 hicimos desde cero, en V2 está en gran parte hecho.

## 1. Identificación de la plataforma V2 `✅ (fuentes públicas)`
- **Modelo comercial:** DJI **FPV Goggles V2**, model **FGDB28**; pantalla 1440×810, 144 Hz,
  ancho de banda máx. 40 MHz. (dji.com specs)
- **Codename interno:** **gl170 / gp150**. Proceso base de UI: **`dji_gls_wm150`**
  (la V1 era `gl150` / `dji_glasses`). (wiki fpv-wtf)
- **SoC: DJI "P1" (codename "Pigeon")** `🟡` — ARM dual-core + varios coprocesadores; según
  un análisis secundario (SUAS News 2022) sería una versión personalizada de un SoC **Leadcore**
  temprano. Tratar como comentario informado, no confirmado.
- **Familia de silicio compartida:** V2 goggles (gl170), DJI FPV Air Unit (**wm150**),
  Caddx Vista (**lt150**), Runcam Link, FPV Goggles V1 (gl150) comparten el P1/Pigeon.
- **Contraste con G3 `✅`:** G3 corre un **Exynos 9810** (app processor grande, Android 9).
  La V2 corre el **P1/Pigeon** (chip mucho más pequeño, dual-core + coprocesadores). Son
  plataformas de otra clase y generación. **Nota cruzada:** en G3 el *módem analógico* referencia
  el codename "pigeon" (`/vendor/modem_firmware/.../.pigeon_bringup_done`), pero eso es el
  **baseband de radio** de la G3, no su procesador principal; en la V2 "Pigeon" sería el
  procesador **principal**. No confundir los dos roles.

## 2. Ecosistema de root/RE ya existente `✅ (fuentes públicas)`
La comunidad **fpv-wtf** ya resolvió el acceso profundo a esta familia:
- **`margerine`** — exploit de root + habilitador de ADB. README lista **FPV Goggles V2
  (gl170/gp150)** entre los dispositivos soportados (junto con wm150, lt150, gl150).
- **`wtfos`** — SO de paquetes propio encima del stock (modelo **opkg**, estilo Debian);
  añade paquetes de la comunidad (overlay OSD Betaflight en el DVR, incluso DOOM nativo).
- **`butter`** — habilita **fastboot** y puede **downgrade→root(margerine)→re-upgrade**.
- **Configurator** (web/app) orquesta rootear, instalar wtfos y gestionar paquetes.

⇒ Implicación: para la V2, el equivalente a nuestro "ADB persistente + loader + plugins" de G3
**ya está construido y es abierto**. El valor añadido nuestro no sería rehacerlo, sino (a) usarlo
con seguridad en el par bueno, (b) ir más allá de wtfos hacia las features concretas que Felipe
quiere, (c) cubrir lo que wtfos no hizo.

## 3. Gates críticos (lo que condiciona todo) `✅/🟡`
- **Gate de firmware `✅`:** el root solo funciona en FW **V01.00.0606 / 0608**. DJI publicó
  después **01.00.06.07** (y posteriores) que **rompen** margerine/wtfos. ⇒ si la V2 de Felipe
  está actualizada por encima de 0608, **no se rootea directo**.
- **Downgrade = reflash `✅`:** la vía para FW nuevo es **butter** (fastboot + downgrade). Eso es
  **exactamente la zona de riesgo de brick** que prohibimos en el par bueno. Es un camino
  trillado y con recuperación (butter re-upgradea), pero **no es cero riesgo**.
- **Dependencia externa `🟡`:** el downgrade depende de que DJI **siga sirviendo** una FW
  vulnerable. Si dejó de servirla, el downgrade podría fallar. La propia wiki lo anota como riesgo.
- **Estado 2025-2026 `🟡`:** no se pudo confirmar actividad reciente del proyecto; la evidencia
  clara es de ~2022-2023. **Pendiente:** verificar en GitHub/Discord de fpv-wtf el estado actual.

## 4. Lectura para los objetivos de Felipe `🟡`
- **Analógico/FPV, UI/ajustes ocultos, overlays:** wtfos ya hace overlay OSD + DVR + paquetes.
  Gran parte de "habilitar lo olvidado" cae en territorio ya explorado por la comunidad.
- **Compatibilidad de drones:** mismo principio que la nota [`EXTENSION_O4_V2.md`](EXTENSION_O4_V2.md):
  lo decide la **generación de radio** del silicio (O3/OcuSync). Habilitar un dron que comparte
  generación de radio puede ser cuestión de firmware; saltar a una generación superior (p. ej. O4)
  es techo de hardware, no curable por software. Pendiente mapear qué drones comparten radio con la V2.

## 5. Siguientes pasos (orden)
1. `🟡 → ✅` **Confirmar el modelo exacto** de Felipe (FPV Goggles **V2** = FGDB28/gl170, **no**
   "Goggles 2" de 2023, que es otra plataforma y **no** soportada por wtfos). — *pendiente de Felipe.*
2. **Leer el FW actual de SU par** (dato read-only, sin tocar nada): ¿está en ≤0608 (rooteable
   directo) o por encima (requeriría downgrade/reflash)? Esto decide si el proceso es 0-riesgo o no.
3. Verificar estado actual de fpv-wtf (margerine/wtfos/butter) y disponibilidad de FW vulnerable.
4. Con eso, dictamen: **(a)** proceso 0-riesgo (ya en FW rooteable) vs **(b)** requiere reflash
   (⇒ esperar unidad de sacrificio) vs **(c)** ir más allá de wtfos para features concretas.

## 6. Fuentes (públicas)
- DJI FPV Goggles V2 specs (FGDB28, 1440×810, 144 Hz, 40 MHz): dji.com/fpv/info, dji.com specs.
- fpv-wtf: github.com/fpv-wtf/wtfos, /margerine, /butter; wiki "Activating the DJI FPV Combo".
- Guía comunidad (OscarLiang): oscarliang.com/fpv-wtf-root-hack-dji, /fpv-wtf-dji-goggles-osd.
- SoC P1/Pigeon + Leadcore `🟡`: suasnews.com (2022).

## Commits
- `cb038a8` — docs(v2): bitacora V2_RECON -- Fase 0 de reconocimiento de las FPV Goggles V2

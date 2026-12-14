# THINKERGLASS — Reconocimiento (proyecto externo G3)

Bitácora de investigación web sobre **TinkerGlass**, un framework de mods de código
abierto para las **DJI Goggles 3**. Investigación sin hardware, sin secretos, solo
lectura de sitios públicos y repos. Fecha: 2026-12-14.

Leyenda: ✅ confirmado (con URL) · 🟡 probable/parcial · ❌ no encontrado/descartado.

## Resumen ejecutivo

- ✅ **TinkerGlass existe y es muy relevante para nosotros.** Es un framework de mods
  **open source (AGPL-3.0-or-later)** para **DJI Goggles 3** (firmware `01.00.1600`),
  instalable desde el navegador por **WebUSB**. Org GitHub `tinkerglass-org`.
- ✅ **Está construido sobre `toolya` + `natartos` de `grom-labs`**, es decir sobre el
  **mismo toolya que nosotros usamos** (root/ADB por WebUSB) y sobre un framework de
  mods por `LD_PRELOAD` que engancha `dji_glasses`. El `toolya` de grom-labs apunta
  explícitamente al modelo **`E3T zv902`** — el mismo identificador de nuestra G3.
- ✅ **Tiene un mod "Analog FPV" que hace lo mismo que nuestro frente analógico**:
  recibir vídeo analógico 5.8 GHz con la **propia radio O4 de las gafas**, cargando un
  "pequeño programa de recepción en su RAM" y combinando las 4 antenas. Solape directo
  con nuestra vía (bring-up del módem Sparrow2 + recepción IQ + diversidad MRC).
- 🟡 Proyecto **nuevo y muy activo**: primeras releases 28-nov-2026, última **v0.3.0 el
  06-dic-2026** (8 días antes de esta nota). 162★ en el repo principal.

## 1. Qué es y qué hace — ✅

Fuente: https://dev.tinkerglass.org/ , https://dev.tinkerglass.org/about ,
https://dev.tinkerglass.org/mods , https://github.com/tinkerglass-org/tinkerglass

- **Plataforma de mods para DJI Goggles 3** que se instalan desde Chrome/Edge (o Chrome
  Android) por USB-C vía **WebUSB**, sin descargar nada ni crear cuenta. En Windows pide
  el driver **WinUSB** sobre el "BULK Interface (Interface 4)" con **Zadig** (mismo
  patrón de driver que manejamos nosotros).
- **Hardware/firmware:** solo **Goggles 3**, validado en firmware **`01.00.1600`**. **No
  menciona N3** ni otros modelos.
- **No toca las particiones stock**: añade sus ficheros junto al software de DJI, con
  autoarranque opcional que se desactiva si algo falla, fallback al menú stock y
  desinstalación en un clic (restaura, con opción de conservar settings). Runtime: un
  "launcher/superthe third-party framework" de ~50 KB llamado `tgd` + preload loader + directorios de mod
  aislados. ADB se describe como "modificación no autorizada del propio dispositivo".

### Mods publicados (https://dev.tinkerglass.org/mods) — ✅

1. **Analog FPV** (BETA v0.3.2) — "Analog 5.8 GHz video, received by the goggles' own
   radio." Sin receptor externo: usa la **radio O4**, **combina las 4 antenas**,
   búsqueda de banda y barra rápida. **"restarts the goggles' O4 radio with a small
   receive program in its RAM while analog is on, and with DJI's firmware afterwards."**
   Apaga el enlace 2.4 GHz a los mandos DJI mientras está activo; añade una fila ANALOG
   al menú "Select Aircraft"; HUD de recepción por `core.display`; reescribe los frame
   times de sus grabaciones analógicas en la SD. Requiere G3 fw 01.00.1600.
2. **PC Display** (v0.5.0) — gafas como monitor de PC por USB con **head tracking**
   (H.264/HEVC, decodificación HW); único mod con head tracking; empareja con
   `eyepiece-pc`.
3. **Screen Cast** (BETA v0.4.0) — liveview (con OSD) o NV12 crudo a un PC por USB o red
   (sin password/cifrado).
4. **OSD Fonts** (v0.4.0) — tipografías del OSD del FC (Betaflight MAX7456 / INAV HD /
   TTF propia) y de los readouts de las gafas; no escribe a disco.
5. **Network** (BETA v0.3.0) — hotspot Wi-Fi o unirse a una red; carga el driver
   `sprdwl`, `hostapd`/`wpa_supplicant` + `dnsmasq`/DHCP.
6. **Background** (v4.5.1) — fondo del home (imagen propia 1920×1080 JPEG o builtin).
7. **Aircraft List** (v1.1.2) — oculta aeronaves de la lista "Select Aircraft".
8. **Sounds** (v1.3.0) — sonidos de botones/zumbador vía el buzzer player de DJI.

No menciona **SDR** como tal, pero el mod Analog FPV es efectivamente recepción RF por
la radio O4 (equivalente funcional a nuestra vía).

## 2. Repositorio, autoría, licencia, actividad — ✅

- **Repo principal:** https://github.com/tinkerglass-org/tinkerglass
  - Licencia **AGPL-3.0-or-later**. ~162★, ~40 forks, 746 commits en `main`, 17 issues /
    23 PRs abiertos. Lenguajes (inferido por estructura): TypeScript, Svelte, C.
  - Estructura: `mods/<id>/` (`mod.json` + C + assets + `web/Panel.svelte` opcional),
    `host/web/` (app SvelteKit/PWA), `host/cli/` (`./tg`), `host/core/`, `device/sdk/`,
    `device/runtime/` (`tgd`, preload, init.rc), `device/core/` (core.display,
    core.menu, core.settings, core.hub), `contract/` (device paths, labels, limits,
    **firmware matrix**), `docs/`, `.github/workflows`.
  - Releases: **v0.1.0 (28-nov), v0.1.1 (28-nov), v0.2.0 (05-dic), v0.3.0 (06-dic)**
    (2026). Dev build actual: `0.3.0-dev-93a7c08`.
- **Repo PC:** https://github.com/tinkerglass-org/eyepiece-pc — lado PC de "Eyepiece";
  captura pantalla, codifica, envía por USB; recibe actitud de cabeza a 100 Hz y la pasa
  a **opentrack**; UI web local. AGPL-3.0-or-later, ~14★, 108 commits. Probablemente
  **Rust** (hay `Cargo`/`crates/`). 🟡 lenguaje inferido.
- **Base (lineage):** https://github.com/grom-labs/natartos y https://toolya.dev /
  https://github.com/grom-labs/toolya
  - **toolya** (grom-labs, AGPL-3.0): "Root your goggles from a browser tab" — ADB+root
    por **WebUSB**, shell, screen, counters. Salida de ejemplo cita **`E3T zv902`**
    (= nuestra G3). Donaciones Ko-fi/cripto. Es el **mismo toolya que empleamos**.
  - **natartos** (grom-labs, AGPL-3.0, v0.1.0, ~19★, 11 commits): "A per-session mod
    framework for your goggles, built on top of toolya's root." Instala un loader
    `LD_PRELOAD` + mods opt-in en `/vendor`, **engancha `dji_glasses` en runtime**; mods
    no sobreviven reboot (per-session). Único dispositivo verificado: **DJI Goggles 3**.
- **Comunidad:** Discord (tinkerglass: discord.gg/VDQUHDF6An; toolya: discord.gg/dDPb7CnmBb).
- **Autoría:** no hay nombres individuales; org `tinkerglass-org` y `grom-labs`.
- **Legal:** "not affiliated with, authorized, or endorsed by DJI".

## 3. Comparación respecto a "los otros"

| Eje | TinkerGlass (grom-labs) | Nuestro WTF-G3 / visualRea | the third-party framework (tercero) | fpv-wtf / wtfos |
|---|---|---|---|---|
| Target | ✅ G3 (fw 1600) | ✅ G3 (`e3t_zv902`, 1400/1600) | ✅ G3 (fw 1600) | ❌ V1/V2/Pigeon (no G3) |
| Analógico 5.8 por radio O4 | ✅ mod "Analog FPV" (BETA) | ✅ frente analógico (en curso) | ✅ sellado | ❌ |
| Técnica radio | programa de RX en RAM de la O4, 4 antenas combinadas | bring-up Sparrow2 por bypass de firma + DSP forge + tap IQ (MRC) | carga dsp/l1c/cp/ap alternativos | n/a |
| Root/ADB | ✅ por WebUSB (toolya) | ✅ ADB/root (comparte toolya) | propietario | ✅ (margerine/configurator) |
| Mods/plugins | ✅ SDK `mod.json`, LD_PRELOAD (natartos), tgd | ✅ plugins managed en the third-party framework/dji_glasses | plugins sellados | ✅ wtfos pkgs/modloader |
| OSD | ✅ OSD Fonts (BF/INAV) | parcial | ✅ | ✅ msp-osd |
| Monitor PC + head tracking | ✅ PC Display + eyepiece-pc (opentrack) | ❌ (no lo tenemos) | ❌ | dji-moonlight (V2) |
| Open source | ✅ AGPL-3.0 | interno (apto público) | ❌ de pago/cerrado | ✅ GPL |
| Madurez | 🟡 nuevo (nov-2026), muy activo, releases | investigación avanzada en RE del DSP | producto pulido | maduro pero otro HW |

### Solape y diferencias

- **Solape fuerte con nosotros y con el tercero**: los tres hacen analógico en G3
  reprogramando la **misma radio O4/Sparrow2**. TinkerGlass lo hace cargando un pequeño
  programa de recepción en la RAM de la O4 y combinando 4 antenas — la **misma idea** de
  nuestro tap IQ (2 cadenas complejas en `0x73200000`, MRC) y del bring-up por bypass.
- **TinkerGlass y nosotros compartimos base**: ambos sobre **toolya** (grom-labs). Su
  capa de mods (natartos: `LD_PRELOAD` sobre `dji_glasses`) es el mismo punto de
  enganche que trabajamos para plugins. No es un rival distinto del stack: es **el mismo
  linaje toolya/natartos, ahora con app web + marketplace + mods propios**.
- **Cubren cosas que a nosotros nos faltan**: **PC Display con head tracking**
  (`eyepiece-pc` → opentrack), **Screen Cast**, **Network (hotspot)**, **OSD Fonts** y
  **Sounds** empaquetados y con UI de instalación en navegador. Su empaquetado/UX está
  más pulido que nuestro instalador por scripts.
- **Diferencia clave vs the third-party framework**: TinkerGlass es **abierto (AGPL)** mientras the third-party framework es
  cerrado/de pago. TinkerGlass es por tanto una referencia de implementación legible,
  no una caja negra.

### ¿Nos es útil? — valoración

- 🟡 **Muy útil como referencia técnica y de validación cruzada**, sobre todo el mod
  **Analog FPV**: confirma de forma independiente que la vía "RX en la radio O4 + combinar
  antenas" es viable en G3 fw 1600, justo nuestra hipótesis. Leer su diseño (no copiar
  binarios) puede acelerar/validar nuestro bring-up y el compositor.
- ⚠️ **Licencia AGPL-3.0**: copyleft fuerte. **Incompatible con reutilizar su código en
  algo que no vaya a liberarse como AGPL.** Dado que visualRea se publicará abierto, es
  técnicamente combinable, pero **solo si asumimos AGPL** para lo derivado; mezclar con
  OpenDJI (MIT) exige cuidado. **Regla práctica: tratarlo como fuente de ideas/validación
  y citar procedencia; no pegar su código ni sus binarios** salvo decisión explícita de
  Felipe sobre licenciamiento.
- 👀 **A vigilar**: proyecto nuevo (nov-2026) y muy activo; releases semanales. Conviene
  seguir su Discord/releases: comparte toolya con nosotros y avanza en el mismo HW, así
  que sus cambios pueden afectar/adelantar nuestro trabajo (p.ej. su firmware matrix y su
  SDK de mods).

## Análisis profundo + decisión estratégica

Segunda fase (2026-12-14): lectura a fondo del mod analógico de TinkerGlass para
decidir si seguir desarrollando lo nuestro, parar+contribuir, o híbrido. Fuentes
leídas (solo público): `mods/analog/README.md`, `mods/analog/SYNC.md`, árbol de
`mods/analog/` (incl. `view/mrc4.c`, `view/cp_hook`→`hook/cp_hook.c`, `hook/cp_mrc4.h`,
`view/fm_cvbs_demod.*`, `view/gfsk.c`, `view/iq_pack.h`, **`view/LICENSE.OpenDJI`**),
release notes v0.1–v0.3 e issues (#99, #108, #136, #137, #170).
URLs en §Fuentes. Leyenda ✅/🟡/❌ como arriba.

### A) ¿Está REALMENTE resuelto su analógico en G3, y a qué nivel? — ✅ sí, a nivel de producto

Fuente: `mods/analog/README.md`, `mods/analog/SYNC.md` (raw en GitHub).

- ✅ **Recepción por la radio O4 = hook de RAM sobre firmware stock de DJI, NO firmware
  forjado.** Reinician la radio "como hace el servicio de DJI", cargan un **pequeño hook
  de recepción en la RAM del AP** del Sparrow2, cambian **una tabla en RAM** para que la
  búsqueda acepte canales analógicos, y **dejan el firmware de radio de DJI intacto** (no
  escriben a `/system` ni `/vendor`; el hook se recarga en cada arranque de analógico).
  **No describen bypass de firma ni imagen de firmware propia**: el README dice que "no
  dice si las imágenes están firmadas ni cómo se tratan los chequeos de firma" —
  simplemente **comparan builds/punteros/palabras conocidas y abortan si difieren**
  (misma filosofía fail-closed que nuestro `dw 0x894 == 0000a625`).
- ✅ **Diversidad / combinación de 4 antenas por el core CP ocioso.** Con el offload de 4
  antenas (por defecto) cargan una **segunda imagen (companion, `cp_hook`) en la ITCM libre
  del Cortex-M7 "CP" ocioso a 624 MHz** (verificando antes la instrucción idle stock). Ese
  M7 calcula pesos + bias DC y **combina las 4 antenas por MRC en un bucle DSP Thumb-2**
  (`hook/cp_mrc4.h`, `view/mrc4.c`), enviando **I/Q combinado de 8 bits a ~31 MB/s**. Con 2
  antenas manda las dos mejores (alineadas por fase, ponderadas por ruido de fase). Si el
  offload está off/no disponible, **combinan en Linux con NEON** (fallback). Ancho de banda
  10 o 20 MHz.
- ✅ **Demod FM/CVBS en el AP (Linux), proceso `analog_view`** (no en el M7, no en el DSP
  CEVA). Quitan DC, demodulan, decodifican línea a línea, quitan clicks de 1 muestra;
  **color por coherencia de fase entre líneas** (PAL: líneas alternas). `SYNC.md` detalla
  un enganche de línea/campo muy afinado (ventana ±1 µs, ±250 ppm, relock a ~2000 líneas).
- ✅ **RX continua con AGC propio** (el hook fija los registros de ganancia, baja dentro
  del cuadro al acercarse a fondo de escala y sube tras un valle; fallback al AGC stock).
- ✅ **Calidad de producto:** NTSC 59.94 Hz / PAL 50 Hz (auto-detectado), 4:3 1440×1080 o
  16:9 1920×1080, grabación 29.97 fps NTSC, **latencia cámara→ojo ~27 ms (≈6 ms más que un
  Skyzone 04X Pro)**. Probado con 1 TX NTSC en banco y en vuelo.
- 🟡 **Límites que admiten:** PAL solo probado con señal **sintética**; varios TX a la vez
  sin probar; a 10 MHz hay eco leve en bordes del OSD; a 20 MHz con el AGC fallback ~1 de
  cada 500–1000 cambios de ganancia cuelga la radio (reinicio de pocos s); ~1 s para
  imagen al cambiar de canal (hasta ~10 s si hay que reiniciar la radio). Issue **#99**
  (abierto): en una G3 con `omc_init=0x20459` en vez de `0xa625` el mod aborta por
  "radio firmware mismatch" — **es exactamente nuestro problema de perfil** (ver §B).
  #137 (2.4 GHz GFSK junto al analógico) e #136 (switch de aspecto, cerrado).

**Conclusión A:** su analógico en G3 fw1600 está **resuelto a nivel de producto** (color,
cuadro completo, baja latencia), **muy por encima de nuestro último resultado** (ANALOG_RF_
BRINGUP_G3_1600 §7: ~8,6 fps, B/N, entrecortado). Y lo lograron por una **arquitectura
distinta a la que nos habíamos propuesto**: en vez de demodular FM en el DSP (lo que nos
exigía forjar el `dsp.img`), **offload del MRC al Cortex-M7 CP ocioso + demod en el AP**,
sorteando el cuello de botella de captura por ráfagas de IQ por USB que nosotros habíamos
identificado como nuestro techo.

### B) ¿Qué tenemos NOSOTROS que ellos NO? — ✅ cosas reales y una directamente útil

Contrastado con `ANALOG_RF_BRINGUP_G3_1600`, `ANALOG_MRC_DSP`, `DSP_FIRMWARE_FORGE`,
`DSP_RX_DISASM`, `STOCK_MODEM_FW_RE`, `LK_VERIFY_BYPASS`, `01_ESTADO_ACTUAL`,
`04_INGENIERIA_INVERSA_PENDIENTE`.

1. ✅ **Mapa multi-perfil Sparrow2 ↔ dron emparejado** (`ANALOG_RF_BRINGUP_G3_1600` §"Mapa
   perfil"): `pigeon_current_type` lo fija el **dron emparejado/en recepción**, no la
   unidad (O4 Pro=`za530_pro`, Mini 4 Pro=`wa140`, O3=`wm1695`, O4 lite=`za530_lite`,
   Neo 2=`wa020`, Avata 360=`wa530`, Avata 1/2=`wa520`), con `ap.img` sha256 + plain_ck por
   perfil. **Esto explica y resuelve su issue #99** (el que ve `omc_init` distinto tiene
   otro perfil por otro dron). **Es la contribución más directa y valiosa** y es conocimiento
   de RE (no código AGPL).
2. ✅ **RE profundísima del DSP CEVA-XC**: desensamblador (`DSP_CEVA_TOOLKIT`), ISS/semántica
   (`DSP_CEVA_TRACE32_SIM`), **forge de `dsp.img` sin la clave TBIE** (bypass #2 en LK +
   keystream por oráculo, `DSP_FIRMWARE_FORGE`/`LK_VERIFY_BYPASS`), tap IQ en `0x73200000`.
   🟡 **Ellos NO lo necesitan para su arquitectura actual** (usan el M7 CP, no el DSP, y
   hookean stock-en-RAM, no forjan imágenes). Es nuestro activo más único pero **hoy fuera
   de su ruta crítica**; solo valioso si alguna vez quieren más offload (combinación/demod
   en el DSP) o cargar código no-stock.
3. ✅ **Toda la RE de the third-party framework** (VARTD001/TEE, DUML/DUSS/PLB1, `the third-party framework-removal`, `goggles-ui`,
   persistencia ADB/watchdog): es **otra pista por completo**; TinkerGlass **no toca the third-party framework**
   (es su propio stack natartos/toolya). No transferible a su repo, pero sigue siendo
   conocimiento único nuestro si ese objetivo le importa a Felipe.
4. ✅ **Ruta de recuperación a stock oficial** (`dji-assistant-firmware-safe-stock`) y
   backups eMMC completos: valor de seguridad/soporte.
5. 🟡 **Material FM/CVBS de prueba** (`test_fm_cvbs`: NTSC PSNR 25 dB; vectores PAL/NTSC
   sintéticos): complementa su plan de PAL (su PAL solo es sintético; issue **#170** ya
   pide "analog measurement log, PAL test plan").

### C) Gaps de ambos lados

- **De ellos (lo que les falta):** PAL en el aire; varios TX simultáneos; perfiles ≠
  `za530_pro`/robustez multi-dron (#99); medir si el firmware DJI transmite durante el
  search (#137); cuelgue de radio a 20 MHz con AGC fallback; el DSP CEVA queda **sin usar**
  (headroom potencial que nosotros sí sabemos explotar).
- **De nosotros (lo que seguía abierto y ellos ya cubren):** calidad analógica (fps/color/
  latencia) — nunca llegamos a cuadro completo ni color; nuestra vía de **forge de DSP**
  es pesada y, visto lo suyo, **probablemente innecesaria para el objetivo de vídeo
  analógico**. Fuera del analógico seguimos con the third-party framework Fase F/U sin ejecutar
  (`01_ESTADO_ACTUAL` §2) — pista aparte.

### D) Lectura honesta y recomendación

- **¿Está "solucionado todo"?** Para el **objetivo de vídeo analógico en G3** (nuestro
  frente más grande): **sí, y mejor que lo nuestro**, por TinkerGlass, con código abierto
  legible. Seguir puliendo en paralelo nuestro propio receptor para alcanzar su calidad
  sería **duplicar trabajo de bajo valor**. El forge de DSP (nuestro gran "siguiente
  frente") queda **en entredicho como ruta necesaria**: ellos llegaron al vídeo fluido sin
  él, usando el M7 CP ocioso.
- **Recomendación: HÍBRIDO (parar el chase de calidad + contribuir).** Concretamente,
  aportar a su repo (bajo **AGPL**, citando procedencia "visualRea/WTF-G3, derivado de RE
  propia", **sin pegar binarios ni imágenes de firmware**):
  1. **El mapa `pigeon_current_type` ↔ dron + digests por perfil** para cerrar **#99** y dar
     soporte multi-perfil / error claro. Alto valor, directo, es conocimiento de RE.
  2. **Datos/método de prueba FM-CVBS y plan PAL/multi-TX** (encaja con #170): nuestros
     vectores sintéticos y mediciones de PSNR/fps.
  3. **Oferta "a futuro" del toolkit CEVA-XC** (desensamblador + ISS + método de forge) por
     si quieren empujar combinación/demod al DSP y liberar aún más el AP/USB — nuestro
     activo más único, hoy fuera de su ruta pero potencialmente estratégico.
- **Mantener como pista propia** (no la cubre TinkerGlass): la **RE de the third-party framework** y la
  **recuperación a stock oficial**, si a Felipe le siguen importando.
- ⚠️ **Licencia:** contribuir a su repo implica **AGPL-3.0**. Para visualRea (apto-público)
  es asumible en lo que se aporte, pero **mantener separado** nuestro código derivado de
  OpenDJI (MIT) y **nunca** subir binarios/imágenes de firmware (regla `ANALOG_PIPELINE_
  DECISION` §5). Las aportaciones 1 y 2 son documentación/datos y **no contaminan** nuestro
  código.
- **Decisión sugerida en una línea:** *parar el desarrollo paralelo del receptor analógico
  y pasar a contribuir conocimiento puntual (perfiles, PAL/medición, y oferta del toolkit
  DSP) a TinkerGlass; conservar la RE de the third-party framework como track propio.* Decisión final de Felipe.

## Pendiente / siguientes pasos

- 🟡 Si Felipe aprueba el híbrido: redactar el aporte del mapa de perfiles para el issue
  **#99** (texto + tabla, sin binarios) y sumarse al **#170** (PAL/medición). Confirmar
  postura AGPL antes de abrir PR.
- 🟡 Revisar en detalle `mods/analog/view/mrc4.c`, `hook/cp_mrc4.h` y `view/LICENSE.OpenDJI`
  para fijar el alcance exacto del linaje OpenDJI compartido (solo lectura; sin copiar).
- 🟡 Confirmar el lenguaje de `eyepiece-pc` (probable Rust) si interesara su head-tracking.
- 🟡 Decisión de Felipe sobre postura de licencia (AGPL) antes de reutilizar o aportar código.

## Fuentes

## Fuentes

- https://dev.tinkerglass.org/ · /about · /mods
- https://github.com/tinkerglass-org/tinkerglass · /releases · /eyepiece-pc
- https://toolya.dev · https://github.com/grom-labs/toolya
- https://github.com/grom-labs/natartos
- https://raw.githubusercontent.com/tinkerglass-org/tinkerglass/main/mods/analog/README.md · .../mods/analog/SYNC.md
- https://github.com/tinkerglass-org/tinkerglass/tree/main/mods/analog · /releases · issues #99 #108 #136 #137 #170

## Commits

- `c94c8fa` — docs(temas): reconocimiento de TinkerGlass (framework de mods G3, AGPL)
- `5fa656a` — docs(temas): registra el hash del commit anterior en THINKERGLASS_RECON
- (este commit) — docs(temas): análisis profundo del mod analógico de TinkerGlass + decisión estratégica

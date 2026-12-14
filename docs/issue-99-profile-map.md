# Aporte para issue #99 — "radio firmware mismatch" (`omc_init=0x20459` en vez de `0xa625`)

> Texto listo para postear como comentario del issue #99 o como cuerpo de un PR a vuestra
> *firmware matrix*. Datos de RE del **firmware stock de DJI** (`/vendor/modem_firmware/sparrow2`)
> y mediciones propias en una G3 `e3t_zv902`, fw `01.00.1600` (build `38460`). Sin binarios ni
> firmware: solo checksums de cabecera (en claro) y sha256 de las imágenes stock que ya vienen
> en cualquier G3. Leyenda: ✅ confirmado · 🟡 parcial/a confirmar.

---

## TL;DR

`omc_init` no es un valor de versión: es **la dirección de entrada de la rutina de init del
OMC en la imagen del AP (Cortex-M7) del módem Sparrow2**. Esa dirección **cambia según el
perfil de firmware de radio que está cargado**, y el perfil **no depende de la unidad de gafas**
sino del **dron DJI emparejado / en recepción** en ese momento (selector `pigeon_current_type`).
`0xa625` es el valor del perfil **`za530_pro`** (unidad aérea O4 Pro, que es también el
emparejamiento por defecto). `0x20459` es otro perfil, cargado porque esa G3 estaba emparejada
con otro dron. El chequeo falla cerrado, como debe; lo que falta es **tener la dirección por
perfil** y **elegir según `pigeon_current_type`** (o según el fingerprint del `ap.img`).

## Qué es `omc_init` y por qué `0xa625` ✅

- En el `ap.img` del Sparrow2 (código Cortex-M7, Thumb-2, dirección de carga `0x00000400`,
  ITCM del hook en `0x51000`), hay una rutina stock de init del OMC. Su **dirección de entrada**
  es lo que medís como `omc_init`.
- En nuestra puesta en marcha del receptor usamos exactamente la misma señal fail-closed que
  vosotros: antes de instalar el hook, leemos la palabra en el `ap.img` en RAM y abortamos si no
  coincide. Para el perfil **`za530_pro`** esa palabra es **`0x0000a625`** (coincide con vuestro
  valor "esperado"). Es una confirmación **independiente**: dos proyectos distintos leen `0xa625`
  como el `omc_init` de za530_pro/por defecto en G3 fw1600.
  - Procedencia nuestra: `framework/sdr/s2_ap_bringup.py` (`expected_omc = "0000a625"`,
    `omc_check_addr = 0x894`, `omc_slot = 0x898`) y `docs/temas/ANALOG_RF_BRINGUP_G3_1600.md`.
- Por tanto, `omc_init=0x20459` ≠ `0xa625` significa, simplemente, **otro perfil de `ap.img`**
  (otra rutina de init en otra dirección), no una unidad defectuosa. El chequeo os protegió.

## El perfil lo fija el dron emparejado, no la unidad ✅

- El selector en el dispositivo es `pigeon_current_type` (p. ej. en
  `/cali/sdr/nvram/pigeon_current_type`) y nombra un subdirectorio de
  `/vendor/modem_firmware/sparrow2/<perfil>/` con su juego de imágenes
  (`ap/cp/dsp/l1c/scp.img`, etc.).
- Lo verificamos en hardware: en una misma G3, al cambiar el dron emparejado cambia
  `pigeon_current_type` y, con él, el `ap.img` cargado. Con O4 Pro / emparejamiento por
  defecto → `za530_pro` (`omc_init=0xa625`); con un Mini 4 Pro → `wa140`; etc. **Las dos
  unidades G3 que tenemos son idénticas por dentro**; la diferencia es el dron.
  - Procedencia: `docs/temas/ANALOG_RF_BRINGUP_G3_1600.md` (sección "Mapa perfil Sparrow2 ↔
    dron emparejado") y memoria interna `perfil-sparrow2-depende-dron`.
- Implicación directa para #99: quien reportó `0x20459` tenía la G3 emparejada con un dron
  cuyo perfil **no es `za530_pro`**. Vuestro mod aborta porque la dirección de `omc_init` está
  fijada al perfil za530_pro.

## Mapa `pigeon_current_type` ↔ dron (G3 fw1600) ✅

| Perfil (`pigeon_current_type`) | Dron / unidad aérea |
|---|---|
| `za530_pro` | O4 Pro (air unit) — **también el emparejamiento por defecto** (`omc_init=0xa625`) |
| `za530_lite` | O4 lite |
| `wa140` | Mavic / Mini 4 Pro |
| `wm1695` | DJI O3 |
| `wa020` | Neo 2 |
| `wa530` | Avata 360 |
| `wa520` | Avata 1 y Avata 2 (comparten perfil) |
| `wa030`, `wa233`, `wa521` | otros perfiles presentes en el firmware (no mapeados a un dron concreto en banco) |
| `universal` | perfil genérico; es el más nuevo y el único con un 3.er segmento L1C (`L1C3`) |

(Lecturas de `pigeon_current_type` tomadas cambiando el emparejamiento en banco, solo lectura.)

## Fingerprints por perfil para generalizar vuestra "firmware matrix" ✅

Clave del método: la cabecera `IM*H` de cada `.img` **no va cifrada** aunque el payload sí.
Lleva **`cksum_plain`** (checksum del texto plano) que **identifica la build de forma invariante
entre nonces** (no cambia aunque el cifrado cambie), más el `sha256` del archivo stock tal cual
se entrega. Con eso podéis **clavar el perfil sin descifrar nada**: leéis `pigeon_current_type`,
y/o calculáis el fingerprint del `ap.img` (o `dsp.img`) cargado y lo buscáis en la tabla.

`ap.img` por perfil (el que determina `omc_init`):

| Perfil | `ap.img` cksum_plain (hex) | `ap.img` sha256 (16) | tamaño (B) |
|---|---|---|---|
| `za530_pro` | `0xbc2e9631` | `58b074006d34cfe9` | 317344 |
| `za530_lite` | `0xc529992d` | `499e998e3620daef` | 317344 |
| `wa140` | `0xef2b9bdf` | `e92c15391b62adbc` | 268896 |
| `wa233` | `0xb97c9262` | `ff15d37550c978d3` | 268896 |
| `wm1695` | `0x18dff98b` | `10d395df5e0abeb1` | 309600 |
| `wa020` | `0xeb6033aa` | `b7fae0fbbfcb9992` | 315232 |
| `wa030` | `0x2c3da305` | `4c3374671437f4f7` | 345024 |
| `wa520` | `0x97e878ca` | `385aea2e021629d4` | 265792 |
| `wa521` | `0xada4fc24` | `27db38cfc9a061ac` | 306272 |
| `wa530` | `0x0367dd1c` | `fde7e39be2ce1be3` | 388992 |
| `universal` | `0x3755c77c` | `f4cb5fb52e40efab` | 390336 |

El par `dsp.img` + `l1c.img` también es único por perfil (útil como segunda llave):

| Perfil | `dsp.img` cksum_plain (hex) | `dsp.img` sha256 (16) | `l1c.img` cksum_plain (hex) | `l1c.img` sha256 (16) |
|---|---|---|---|---|
| `za530_pro` | `0x5d266451` | `aa2d3781522eb835` | `0x4e891ef0` | `05563b6cd1182ba8` |
| `za530_lite` | `0x5d26644f` | `196be2753f95eee9` | `0x47831be8` | `a8a8a2e369b0cc9b` |
| `wa140` | `0x19b4ba45` | `30e16fc2c8f4befd` | `0x2c35e983` | `efa4c472ec3a1385` |
| `wa233` | `0x19b4ba3c` | `2946efddb3a76a61` | `0xf7f9a96a` | `7286a18551cd49ef` |
| `wm1695` | `0x126f9735` | `a2271c247b96a958` | `0xc71bf628` | `859142d55e430588` |
| `wa020` | `0x819a6253` | `1e70c2f348b36bef` | `0xf0922c05` | `01f6fc88c810c767` |
| `wa030` | `0x44a06887` | `5a2bc511b7c84e4e` | `0xff882f79` | `7bbbe8ccb6a556f5` |
| `wa520` | `0x450dfccb` | `04c6b8207edf7efa` | `0x88dc0350` | `79e2ef25fda7809f` |
| `wa521` | `0xa0bb90ae` | `a604b6660a6b826a` | `0x2bdb249c` | `ca7fdcdd349074dd` |
| `wa530` | `0x5ef7cfb6` | `68a0b58158d27a4a` | `0x01523183` | `23f2898c043079f0` |
| `universal` | `0x44a0686f` | `f2e1e00178bba087` | `0xec15036e` | `7cb6b48c214e2c70` |

Procedencia: `scripts/sparrow2_fw_manifest.json` (55 imágenes, 11 perfiles × 5 `.img`, cada una
con `cksum_plain`, `date_bcd`, `size`, `sha256`; generado con `scripts/sparrow2_imh_inspect.py`),
`docs/temas/SPARROW2_FW_FINGERPRINTS.md` y `docs/temas/STOCK_MODEM_FW_RE.md`. Son metadatos y
hashes de imágenes que **ya están en cada G3**; no es firmware redistribuido.

Notas de lectura de la tabla:
- `za530_pro` y `za530_lite` comparten tamaños de archivo pero difieren en sha256 y cksum_plain;
  distinguidlos por el hash, no por el tamaño.
- El `cksum_plain` es invariante entre builds con distinto nonce; el `sha256` es del archivo tal
  cual (cambia si DJI re-cifra con otro nonce). Para "misma build, distinto cifrado", comparad
  por `cksum_plain`.

## Cómo generalizar vuestra firmware matrix (propuesta) 🟡

1. **Clave de la matriz = `pigeon_current_type`** (o, en su defecto, el fingerprint del `ap.img`
   cargado). Leedlo al arrancar el mod analógico.
2. **`omc_init` por perfil.** Hoy está fijado a `0xa625` (za530_pro). La dirección de init vive
   en el `ap.img` de cada perfil, así que **hay un `omc_init` por perfil**. Tenéis dos vías para
   poblarlo:
   - resolverlo por perfil (como hicimos con za530_pro=`0xa625`): localizar la rutina de init del
     OMC en el `ap.img` del perfil y tomar su dirección de entrada Thumb;
   - o, de forma defensiva, si el perfil no está en la matriz, **abortar con un mensaje claro**
     ("perfil `<x>` no soportado; empareja con O4 Pro / por defecto (`za530_pro`) para el modo
     analógico") en lugar de un "radio firmware mismatch" genérico.
3. **Mensaje de error accionable.** Reportad el `pigeon_current_type` leído y el fingerprint del
   `ap.img`, para que un usuario (o un issue) identifique el perfil al instante con la tabla de
   arriba.
4. **Workaround inmediato para #99 (sin cambios de código):** emparejar la G3 con un O4 Pro (o
   volver al emparejamiento por defecto) hace que `pigeon_current_type` vuelva a `za530_pro` y
   `omc_init` a `0xa625`; el mod arranca. Lo confirmamos en banco.

## Qué queda por confirmar 🟡

- La **correspondencia exacta `0x20459` → perfil concreto**: no la hemos resuelto porque solo
  verificamos `za530_pro` en hardware (nuestro bringup exige za530_pro). Con el `pigeon_current_type`
  del reporter (o el fingerprint de su `ap.img`) se identifica de inmediato con la tabla.
- Las direcciones `omc_init` de los perfiles ≠ `za530_pro` **no** las hemos extraído una a una;
  damos el método y los fingerprints para poblarlas.

# Huellas del firmware stock del módem Sparrow2 (identificar qué carga el tercero)

Idea de Felipe (2026-12-10): como el firmware del módem va cifrado, **comparar por hash/huella**
el firmware que inyecta el framework de terceros contra todos los firmwares que ya tienen las gafas,
para saber **cuál** usa — sin descifrar nada.

Clave: la **cabecera `IM*H` NO va cifrada**. Lleva `cksum_plain`, un checksum del texto plano que
**identifica la build** y es **invariante entre builds con distinto nonce** (no cambia aunque el
cifrado sí). Así que la comparación es por cabecera, no por payload cifrado.

## Manifiesto de referencia

`scripts/sparrow2_fw_manifest.json` — 55 imágenes stock (11 drones × 5 .img) del volcado
`2026-12-04`, cada una con `cksum_plain`, `date_bcd`, `size` y `sha256`. Solo metadatos y hashes;
**no contiene firmware**. Generado con `scripts/sparrow2_imh_inspect.py`.

## Hallazgo: cada dron tiene un `dsp`/`l1c` único ✅

El `cksum_plain` de `dsp.img` y `l1c.img` es **distinto en cada uno de los 11 drones**, así que ese
par identifica sin ambigüedad el perfil cargado. (`scp.img` se comparte en 2 variantes; `ap`/`cp`
también son únicos por dron.)

| Dron | `dsp` cksum_plain | `dsp` sha256-16 | `l1c` cksum_plain | `l1c` sha256-16 |
|---|---|---|---|---|
| `universal` | 1151363183 | `f2e1e00178bba087` | 3960800110 | `7cb6b48c214e2c70` |
| `wa020` | 2174378579 | `1e70c2f348b36bef` | 4036111365 | `01f6fc88c810c767` |
| `wa030` | 1151363207 | `5a2bc511b7c84e4e` | 4287115129 | `7bbbe8ccb6a556f5` |
| `wa140` | 431274565 | `30e16fc2c8f4befd` | 741730691 | `efa4c472ec3a1385` |
| `wa233` | 431274556 | `2946efddb3a76a61` | 4160334186 | `7286a18551cd49ef` |
| `wa520` | 1158544587 | `04c6b8207edf7efa` | 2296120144 | `79e2ef25fda7809f` |
| `wa521` | 2696646830 | `a604b6660a6b826a` | 735782044 | `ca7fdcdd349074dd` |
| `wa530` | 1593298870 | `68a0b58158d27a4a` | 22163843 | `23f2898c043079f0` |
| `wm1695` | 309303093 | `a2271c247b96a958` | 3340498472 | `859142d55e430588` |
| `za530_lite` | 1562797135 | `196be2753f95eee9` | 1199774696 | `a8a8a2e369b0cc9b` |
| `za530_pro` | 1562797137 | `aa2d3781522eb835` | 1317609200 | `05563b6cd1182ba8` |

(za530_pro = O4 Pro; wa140 = Mini 4 Pro; wm1695 = O3; etc. Ver [[perfil-sparrow2-depende-dron]].)

## Cómo identificar el firmware del tercero

1. **Obtener lo que inyecta.** La imagen que el cargador del tercero entrega al módem (tras quitar su
   capa ChaCha20) se consigue con la herramienta de captura ([USB_CAPTURE_TOOL](USB_CAPTURE_TOOL.md)),
   en las gafas, durante el arranque del analógico. No sale del objeto sellado en disco (ese está
   ChaCha20-cifrado entero; su cabecera no es legible hasta la captura).
2. **Leer su cabecera:** `python -I scripts/sparrow2_imh_inspect.py --json <imagen_capturada>`.
3. **Buscar su `cksum_plain`** (y `sha256`) en `scripts/sparrow2_fw_manifest.json`.
   - **Coincide** con un dron ⇒ ✅ cargan ese firmware **stock sin modificar** (concluyente, el
     `sha256` igual lo confirma byte a byte).
   - **`cksum_plain` coincide pero `sha256` no** ⇒ misma build, distinto nonce/firma: stock de otra
     versión, no modificado en el texto plano.
   - **No coincide con ninguno** ⇒ 🟡 build desconocida o firmware modificado. Dado el muro
     RSA-3072 + TBIE en OTP (ver SEALED_OBJECT_RE), lo más probable sigue
     siendo una build stock que no está en nuestro volcado, no un firmware a medida.

## Estado

- ✅ Manifiesto de referencia listo (no requiere hardware).
- 🟡 La comparación final espera la imagen capturada (herramienta de captura en construcción).

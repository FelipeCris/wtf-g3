# LK_VERIFY_BYPASS — cómo el tercero carga las 4 imágenes 2024-12-11 pese al secure-verify de la LK 1600

> Frente: resolver la paradoja de `ALT_MODEM_BRINGUP.md` / `SEALED_OBJECT_RE.md`. El framework de
> terceros (internamente "the third-party framework"; **fuente de conocimiento interna**, procedencia marcada; NO se pega
> binario en git) activa analógico cargando en RAM del Sparrow2 4 imágenes `IM*H` PRAK/TBIE del perfil
> `za530_pro` build `2024-12-11` (`dsp/l1c/cp/ap`). Esas 4 **fallan la verificación** de la LK stock
> 1600, mientras que las stock-1600 verifican OK en condiciones idénticas (mismo `mb 0x6110bcc9 0x57`,
> misma LK, mismo `modem-pub_key`). ¿Cómo logra el tercero que carguen?
>
> Rama: `research/lk-verify-bypass` (worktree aislado). Solo análisis estático + edición de scripts/docs.
> NO se tocó hardware ni adb en esta sesión.

## Material revisado (solo lectura)

- Logs de consola LK de nuestros propios volcados con control (evidencia nuestra):
  - STOCK (todas verifican): `captures/sparrow2-plain-stock-20261210-220021/lk_uart_stage.log`.
  - ALT (las 4 fallan): `captures/sparrow2-plain-alt-20261210-215628/lk_uart_stage.log`.
- Loader del tercero: `REA-QWEN/work/av_loader_strings.txt` y `av_loader_gate_decomp.txt`
  (decompilado del `libanalog_loader.so` en `captures/full-dump-20261204-160932/.../analog-video/`).
- Mapa LK/consola: `framework/vendor/opendji/findings/sdr/sparrow2-architecture.md` §3–§4.
- Orquestador: `framework/sdr/Invoke-AltModemBringup.ps1` (fase `dump-plain`), `framework/sdr/sparrow2_lk_dump.py`.

---

## ✅ Hallazgo 1 — El fallo exacto es de AUTENTICACIÓN (firma RSA/PRAK), no de LCS ni de key-slots

Comparando los dos logs de consola LK **línea a línea** (mismas condiciones, mismo `modem-pub_key`,
mismo parche no-chain `mb 0x6110bcc9 0x57`):

- STOCK, imagen `dsp`:
  `verify secure image ...` → `Begin verify image:dsp` → **`Verify success.`**
- ALT, imagen `dsp`:
  `verify secure image ...` → `Begin verify image:dsp` → **`failed to auth the image: dsp`** →
  `E:Secure image verify failure` → `E:verify ap image secure fail` → `E:Verify failed.`

Lo mismo para `l1c`, `cp`, `ap` en ALT: todas terminan en `failed to auth the image: <name>`.

**Corrección de pistas falsas (❌ descartadas):**
- `I:lcs should be production` aparece **también en el log STOCK que verifica OK** (antes de
  `Begin verify image:l1c`). **NO** es el discriminante. ⇒ **Hipótesis (b) del contrato (cambiar el
  LCS) queda DESCARTADA**: el LCS no es la causa del rechazo; el mensaje es informativo y sale igual
  en el flujo que sí verifica.
- `no key slot for id=0x45494254/0x45494b54/0x45494346` (ASCII "EIBT"/"EIKT"/"EICF") aparecen
  **idénticos en STOCK (éxito) y en ALT (fallo)**: son slots opcionales ausentes, no el fallo.
- `SE_PRODUCT_LCS` (tras `flash:modem-pub_key`) es idéntico en ambos.

⇒ El único punto donde STOCK y ALT divergen es la línea **`failed to auth the image`** =
**verificación de firma PRAK (RSA-3072)** de la cabecera/payload `IM*H`. Evidencia:
`captures/sparrow2-plain-{stock,alt}-*/lk_uart_stage.log`.

## ✅ Hallazgo 2 — Mismo `modem-pub_key` stock en ambos flujos ⇒ el tercero NO puede pasar la auth "por las buenas"

`modem-pub_key` se flashea desde `/vendor/modem_firmware/sparrow2/bootarea.img` (stock, byte a byte
idéntico; confirmado en `SEALED_OBJECT_RE.md` §CORRECCIÓN y traza `FRIDA_TRACE_ANALOG.md`). Con esa
misma clave pública, nuestras 4 imágenes `2024-12-11` fallan la auth. Como el tercero usa **la misma
LK y el mismo `modem-pub_key`**, su auth **también fallaría** si no hiciera algo extra. Dado que el
tercero sí obtiene vídeo, **tiene que neutralizar la comprobación de auth de la LK**. (Por qué fallan
las 2024-12-11 contra la pubkey 1600 —rotación de clave PRAK entre builds, o anti-rollback de versión—
no cambia el mecanismo del bypass; ambos casos se resuelven parcheando la rutina de auth.)

## ✅ Hallazgo 3 — El loader del tercero lleva un "SEALED PATCH" que aplica a la LK por la vía UART

Cadenas en claro de `REA-QWEN/work/av_loader_strings.txt` (fuera de la región ChaCha20 sellada),
coherentes con una máquina de estados que **parchea la LK en RAM**:

- `sealed patch authentication/hash`  (línea ~368)
- `patch header/size`                 (línea ~136)
- `UART open` / `UART configuration`  (líneas ~52–53)
- `UART path authentication`          (línea ~287)
- `protected loader sequence/UART failed` (línea ~320)
- `native image reconstruction`, `verify-stock`, `prepare-stock-boot`, `transaction identity`,
  `missing verified stock runtime`, `native stock boot did not reach verified runtime`.

Interpretación (🟡→✅ por convergencia): el loader, tras `brload` (LK arriba), **abre y configura la
consola UART de la LK** (`/dev/ttyS1` 921600, la misma que usamos con `sparrow2_lk_dump.py`;
§3 sparrow2-architecture), **autentica por hash un "sealed patch"** (un descriptor con
`patch header/size` = dirección destino + longitud + bytes) extraído de su **región sellada
ChaCha20** y lo **escribe en RAM de la LK** (familia `mb`/`mw`/`fb` de la consola), neutralizando la
rutina de auth. Después flashea `dsp/l1c/cp/ap`, que ahora dan `Verify success`, la LK **sí** los
copia al destino y el chip los descifra (TBIE en OTP). Todo **RAM volátil**; el ciclo de apagado
restaura stock.

⇒ **Esto es la hipótesis (a) del contrato CONFIRMADA en lo cualitativo:** el bypass es un **parche
en RAM de la LK**, de la **misma familia** que el `mb 0x6110bcc9 0x57` no-chain que ya usamos, aplicado
por la **misma consola UART**.

## 🟡 Hallazgo 4 — Los BYTES exactos del parche están en la región sellada (no reconstruibles en estático)

El `patch header` (dirección + tamaño + bytes) vive dentro del bloque ChaCha20 de
`libanalog_loader.so` (offsets `0xc400`–`0x1bbe38`, entropía 8.0; `SEALED_OBJECT_RE.md`). **No** se
puede leer sin la clave del tercero (y no la perseguimos). Por tanto, **la dirección y el valor
exactos del `mb` de bypass NO se obtienen del loader**.

**Vía alternativa para obtener el parche SIN el tercero (RE de la propia LK):** la rutina que imprime
`failed to auth the image: %s`, `Secure image verify failure`, `verify ap image secure fail`,
`Begin verify image:%s` y `Verify success.` vive en el **LK descifrado** (`lk_bllk @0x61100000`).
Localizando esos literales en un volcado de la LK y el `branch` que decide auth-OK/auth-FAIL, se
calcula el `mb <addr> <val>` mínimo que fuerza el camino de éxito (equivalente funcional al sealed
patch del tercero). **Requiere el volcado DESCIFRADO de la LK** (`0x61100000`), que hoy **no** está en
`captures/` (solo tenemos los cores `ap/cp/dsp/l1c`, no el código LK). Se solicita al coordinador.

---

## Entregable 1 — Mecanismo (resumen con estado)

- ✅ El rechazo es **auth de firma** (`failed to auth the image`), no LCS (descartado) ni key-slots.
- ✅ El tercero usa la **misma LK y `modem-pub_key` stock**, así que **neutraliza la auth** de la LK.
- ✅ Lo hace con un **sealed patch en RAM de la LK por la consola UART** (familia `mb`/`mw`/`fb`),
  autenticado por hash (`sealed patch authentication/hash`, `patch header/size`, `UART path
  authentication` en `av_loader_strings.txt`).
- 🟡 **Dirección + valor exactos:** sellados (ChaCha20) ⇒ no reconstruibles del loader. Se derivan
  por RE del **LK descifrado `@0x61100000`** (volcado pendiente; se solicita al coordinador).

## Entregable 2 — Propuesta para `framework/sdr/Invoke-AltModemBringup.ps1` (fase dump-plain)

Dos cambios (implementados en esta rama), que dejan el script listo para el bypass en cuanto se
derive el parche:

1. **`-DumpLk`** (switch): añade al volcado las regiones de **código LK** descifrado
   (`lk_bllk:0x61100000:0x15430`, `lk_blfa:0x00057000:0x1000`) para el RE de la rutina de auth.
   Usar con `-ImgSet stock` (verifica OK ⇒ LK estable). Es el **experimento mínimo** para obtener la
   dirección del `branch` de auth.
2. **`-VerifyBypass <cmd...>`** (array): inyecta `--pre-cmd` extra **antes** de escenificar las
   imágenes, junto al `mb 0x6110bcc9 0x57` no-chain ya presente. Aquí se añade el `mb <addr> <val>`
   del bypass una vez derivado. Ejemplo de uso previsto:
   `-ImgSet alt -VerifyBypass 'mb 0x<AUTH_ADDR> 0x<VAL>' -Yes`.

**Criterio de éxito** (ya fijado en `ALT_MODEM_BRINGUP.md`): con el bypass, las 4 imágenes dan
`Verify success`, la LK copia al destino, y el volcado `-ImgSet alt` **difiere** del `-ImgSet stock`
y del residual (hoy salen iguales por `verify failure`).

## Entregable 3 — Riesgos / seguridad

- ✅ Todo es **RAM volátil**: `brload` + patch `mb`/`mw` + fastboot en RAM. Se restaura con
  `setprop dji.sdrs_agent_service 1` (ya lo hace `sparrow2_lk_dump.py` en `finally`) o apagando y
  encendiendo. **Nada** a flash/OTP.
- ✅ **Nunca** OTP/reflash del Sparrow2 (brick). No se escribe `/cali` ni `/blackbox`.
- ✅ El secure-boot del chip no se debilita de forma persistente: el parche vive solo en la ventana
  LK de esa sesión; el BootROM (clave OTP) sigue descifrando por su cuenta.

## Experimento mínimo en gafas (lo ejecuta el coordinador, con autorización de Felipe)

1. `& $alt -Phase dump-plain -ImgSet stock -DumpLk -Yes` → captura `lk_bllk.bin`/`lk_blfa.bin`
   (descifrados, estables) además de los cores stock. (Volátil; restaura solo.)
2. RE offline del `lk_bllk.bin` (ARM/Thumb Cortex-M7, no AArch64: capstone/llvm-objdump ARM):
   localizar los literales `failed to auth the image`, `Secure image verify failure`,
   `Begin verify image`, `Verify success.`; hallar la función de verificación y el `branch`
   auth-OK/FAIL; derivar el `mb <addr> <val>` mínimo (o `mw`) que fuerza el éxito.
3. `& $alt -Phase dump-plain -ImgSet alt -VerifyBypass 'mb 0x<ADDR> 0x<VAL>' -Yes` → si las 4 dan
   `Verify success` y el volcado alt **difiere** de stock/residual, mecanismo confirmado end-to-end.

## Commits

| Hash | Asunto |
|---|---|
| `96171b7` | docs(lk): bitácora inicial LK_VERIFY_BYPASS — fallo = auth de firma (no LCS); sealed patch del tercero vía UART |
| `8dd1ea3` | feat(sdr): dump-plain — `-DumpLk` (volcar código LK para RE de la auth) y `-VerifyBypass` (pre-cmd del bypass) |

## ✅ LK descifrado volcado y función de auth localizada (coordinador, 2026-12-10 22:29)

`Invoke-AltModemBringup.ps1 -Phase dump-plain -ImgSet stock -DumpLk` → `lk_bllk.bin` (87088 B,
base 0x61100000) en `captures/sparrow2-plain-stock-20261210-222917/` (ignorado). Contiene las 4
cadenas de auth. `framework/sdr/lk_find_auth.py` las localiza y desensambla.

**Función de verificación: 0x6110b0??..0x6110b210** (epílogo único `0x6110b20c: mov r0,r5; add sp,#0x38;
pop {r4-r8,sb,sl,pc}`; devuelve r5). Puertas y códigos de error (todas saltan a 0x6110b20c):
- `-3` (mvn r5,#3) @0x6110b0f6, `-5` @0x6110b112, `-6` @0x6110b15e, `-7` @0x6110b174, `-8` @0x6110b19e:
  estructura/parseo (las imgs del tercero probablemente las pasan).
- **Firma RSA-3072** `bl 0x6110acd0` (r1=0x180=384B sig) @0x6110b1b2 → `cmp r0,#0; beq 0x6110b12a`
  (éxito, back-edge del bucle) / si no → `-9` "failed to auth the image" @0x6110b19e-area.
- Segundo verify `bl 0x6110ada8`/`0x6110ae64` @0x6110b1d4/0x6110b1da → `mov r5,r0; cbnz r0,0x6110b20c`.
- **Checksum** `bl 0x6110c110` ×2 + `add; cbz r0,0x6110b20c` @0x6110b200 / si no → `-0xa`(-11)
  "checksum verify failed".
- 🟡 Hay un **bucle por bloques** (back-edge a 0x6110b12a): el punto de parche depende de dónde ocurre
  el **descifrado+copia al destino** (por bloque dentro del bucle, o en el caller tras return 0). A
  determinar por el subagente.

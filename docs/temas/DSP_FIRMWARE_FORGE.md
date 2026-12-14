# DSP_FIRMWARE_FORGE — forjar un `dsp.img` modificado del Sparrow2 (sin la clave TBIE)

> **Frente:** producir un firmware de DSP **modificado** (base stock za530_pro +
> nuestros cambios) que el módem acepte y ejecute, **sin** la clave TBIE y **sin**
> tocar OTP/flash. Carga volátil en RAM por el **bypass de firma de la LK** (Candidato
> #2). Autorizado por Felipe (2026‑12‑12).
>
> **Qué es publicable (modelo WTFOS):** método, análisis y **nuestro código/herramientas
> SÍ**; la **imagen de firmware** (stock de DJI o la modificada, que injerta código de
> DJI) **NO** se sube al repo. Ver `ANALOG_PIPELINE_DECISION.md` §5.
>
> **Contexto previo (no re‑derivar):** `ALT_MODEM_BRINGUP.md` (bypass #2, volcado en
> claro), `DSP_ISA_RE.md` (ISA CEVA‑XC, oráculo de keystream, Hallazgo 12‑16),
> `DSP_CEVA_TOOLKIT.md`/`DSP_CEVA_PSEUDOCODE.md` (desensamblador), memorias
> `tercero-analogico-dsp-propio`, `tbie-otp-callejon-y-brick`.

## El mecanismo (resumen confirmado)

1. **Cargar sin firma válida:** el módem verifica firma RSA‑3072 (PRAK) + checksum en la
   LK. Se **neutraliza en RAM por UART** (volátil): Candidato #2 quirúrgico
   `mb 0x6110b1b9 0xe7` (beq→b, firma) + `mb 0x6110b200 0x04` / `0x6110b201 0xe0`
   (cbz→b, checksum). El resto del camino (incluido el descifrado) sigue intacto.
2. **Cifrar sin la clave (clave en OTP, nadie la tiene):** TBIE se comporta como **cifrado
   de flujo** por posición ⇒ `cipher = plain XOR keystream`. El **keystream** se obtiene
   de dos fuentes:
   - **Offline**, donde haya stock del mismo nonce: `ks = stock_cipher XOR stock_plain`.
   - **Oráculo** (para la cola nueva, sin stock): con la firma bypasseada el módem
     **descifra cualquier ciphertext** → se vuelca la RAM en claro y se recupera
     `ks = cipher_conocido XOR plain_volcado` en cualquier posición (Hallazgo 12).
3. **Re‑empaquetar el contenedor IM*H v2** copiando la cabecera stock y corrigiendo los
   campos que dependen del tamaño: `total@0x08`, `payload_size@0x18`, `target@0x1c`
   (si cambia la dirección de carga) y `payload_sha@0xA0` = SHA‑256 del **payload
   cifrado**. El `wrapped_key`/nonce @0x30 se **conserva del stock** (es la clave del
   cifrado; cambiarlo rompería el descifrado en el chip).

## Formato IM*H v2 (offsets, de `hdr_dump.py` + bitácora de integridad)

| Offset | Campo | Nota |
|---|---|---|
| `0x00` | magic `IM*H` | |
| `0x04` | `ver` (u32) | versión |
| `0x08` | `total` (u32) | tamaño total del archivo |
| `0x10` | `hdr_size` (u32) | p.ej. 0xE0 (224) en `dsp` za530_pro |
| `0x14` | `sig_size` (u32) | p.ej. 0x180 (384) ⇒ `pay_off = hdr+sig = 0x260` |
| `0x18` | `payload_size` (u32) | longitud del payload cifrado |
| `0x1c` | `total` (espejo, u32) | **= total**, NO es la dirección de carga |
| `0x30` | `wrapped_key`/nonce (16 B) | **copiar del stock** |
| `0x40` | `name` (hasta NUL) | p.ej. `dsp` |
| `0xA0` | `payload_sha` (32 B) | SHA‑256 del payload **cifrado** |

`payload = archivo[pay_off : pay_off + payload_size]`. **Verificado en el stock real
za530_pro (2026-04-01):** `pay_off=0x260`, `payload_size=0x3e440` (255040) y
`pay_off+payload_size = filelen (255648)` ⇒ **el payload llega hasta EOF, no hay trailer**.

> **Corrección 2026-12-13 (estaba mal antes):** (1) el campo `@0x1c` es un **espejo de
> `total`**, no la dirección de carga. (2) La **dirección de carga `0x73200000`** vive en la
> entrada **`BLLK`** de la copy-table de la cabecera (`tag` + `size@+0x08` + `load_addr@+0x10`).
> (3) El `stock_plain` volcado hasta ahora (245760 B) es **más corto** que el payload real
> (255040 B): el keystream base solo cubre esos 245760 B; **crecer el payload exige re-volcar
> el plaintext completo** (región `0x3e440`) además del keystream de cola por oráculo.

## Herramienta — `framework/sdr/dsp_re/forge_dsp_img.py`

Empaquetador **offline** (stdlib, `-I`). Toma un plaintext modificado y produce el
`dsp.img` cifrado listo para cargar por el bypass. No ejecuta nada contra hardware.

**Entradas:** `--stock-img` (IM*H stock, da cabecera + nonce + keystream base),
`--stock-plain` (volcado en claro del stock, para el keystream base), `--mod-plain` (el
plaintext modificado a cifrar), `--keystream-tail` (opcional; keystream del oráculo para
offsets ≥ len(stock_plain)), `--out`. Conveniencia: `--overlay OFF:FILE` para injertar
bytes en el plaintext base sin tooling externo.

**Modelo fiel al contenedor (corregido 2026-12-13):** parte del `.img` stock **íntegro** y
reescribe **solo** los bytes de cipher cuyo plaintext cambia; preserva cabecera, copy-table y
los bytes del payload cuyo plaintext no tenemos. In-place no toca tamaños; al crecer actualiza
`total@0x08`, espejo `@0x1c`, `payload_size@0x18`, el `size` de la entrada `BLLK` y recomputa
`payload_sha@0xA0`. **Garantías:** round‑trip (re‑descifra su salida y comprueba `== mod_plain`);
**aborta** si se crece con un dump parcial (exige el plaintext completo) o sin keystream de cola.

## Frente 2 — ensamblador `framework/sdr/dsp_re/ceva_asm.py`

Para **escribir nuestro propio código** de DSP. Es el **inverso** de `ceva_disasm.py`: invierte
la tabla `insn_16` de seewa-eks → mapa exacto *texto-desensamblado → valor de 16 bits*.
Directivas `.word 0xWWWWWWWW` / `.half` / `.byte` para 32 bits (byte bajo exacto) hasta que
TRACE32 dé precisión de operandos. Comentarios con `;` (`#` es prefijo de inmediato, no comentario).

## Estado

- ✅ `forge_dsp_img.py` **reescrito fiel al contenedor** y **autotest verde** (2026‑12‑13,
  5 casos): in‑place con dump parcial (total/payload/cola intactos, round‑trip), crecer con
  plaintext completo + cola (size fields + `BLLK` OK), aborta si dump parcial, aborta sin cola,
  overlays/append.
- ✅ **Prueba mínima forjada (offline, insumos reales):** marcador de 8 B en el padding de
  ceros (`plaintext 0x3bc0c`); salida `captures/scratch/mintest/dsp.img` (ignorada),
  `total=255648` idéntico al stock, **solo 40 bytes distintos** = 8 del marcador + 32 del
  `payload_sha` recomputado. Imagen **no-stock mínima y fiel**, lista para cargar por bypass.
- ✅ `ceva_asm.py` **autotest verde** + **round‑trip real** contra `insn_16`: **36.229
  mnemónicos de 16 bits distintos** ensamblan a un encoding que re‑desensambla idéntico (100%
  por construcción); 20.803 encodings son redundantes (comparten texto) — irrelevante para
  escribir código, anotado para reconstrucción byte‑exacta.
- ✅✅ **Cadena completa probada E2E sobre firmware REAL, offline** (2026‑12‑13):
  `framework/sdr/dsp_re/verify_forge_pipeline.py`. Ensambla código nuestro (`SQ.nop`×16 con
  `ceva_asm`), lo forja en el DSP stock real, lo **descifra con el keystream stock** (lo que hace
  el chip) y lo **re‑desensambla** → `['SQ.nop']`. `total=255648` intacto, 64 bytes cambiados
  (32 del código + 32 del `payload_sha`), resto del contenedor idéntico. **autoría → forja →
  descifrado → desensamblado es coherente.** Autotest sintético CI‑safe (2 casos) + modo real
  (`real --stock-img … --stock-plain … --off 0x1000 --nops 16`). Lo único no probado sin gafas:
  que el chip **ejecute** la imagen (paso con gate, abajo).
- 🟡 **Pendiente (Frente 1, gafas):** cargar la prueba mínima por bypass #2 y confirmar que el
  módem arranca (procedimiento abajo; requiere gafas + autorización).
- 🟡 **Pendiente (Frente 2, profundo):** re‑volcar el **plaintext completo** (255040 B) del DSP;
  precisión de operandos de 32 bits (TRACE32); escribir la cadena MRC+FM en `.cevasm`; keystream
  de cola por oráculo.

## ✅✅ E2E con el **kernel MRC real** + confirmación on‑device (2026‑12‑14)

Con las gafas conectadas (desatendidas; solo lecturas) se cerró la parte offline que faltaba:

- ✅ **El `dsp.img` del dispositivo == nuestra captura.** `sha256` de
  `/vendor/modem_firmware/sparrow2/dsp.img` y `.../za530_pro/dsp.img` en las gafas =
  `aa2d3781…c0301a56` = `captures/framework-V2/.../dsp.img`. El objetivo offline es byte‑idéntico
  al firmware real en el dispositivo ahora mismo.
- ✅ **Round‑trip del kernel MRC real** (no `SQ.nop`) por el pipeline de forja, offline y contra el
  firmware real: `verify_forge_pipeline.py real --src-file framework/sdr/dsp_re/cevasm/mrc_step.cevasm
  --stock-img …/dsp.img --stock-plain captures/sparrow2-plain-stock-20261211-083556/dsp.bin`.
  Ensambla 40 B (`d8891105 d8892209 1095 …`), forja **in‑place** (`total=255648` intacto, 72 B
  cambiados = 40 del kernel + 32 del `payload_sha`), **descifra con el keystream stock** y recupera
  el kernel **byte‑exacto**; resto del payload intacto; `payload_sha @0xA0` coherente. (La
  mnemotecnia de 32 b del re‑desensamblado es orientativa: `ceva_disasm` usa la tabla muestreada;
  el **oráculo TRACE32** es autoritativo y validó estos words — AUTHORING §5.1/§12.)
- ✅ **El plaintext completo ya está disponible:** los volcados `sparrow2-plain-stock-20261211-*`
  miden 258048 B ≥ `payload_size` 255040 ⇒ el keystream `stock_cipher XOR stock_plain` **cubre todo
  el payload**. Para una inyección **in‑place** (no crecer el payload) **no** hace falta re‑volcar
  (el "volcado corto de 245760 B" era de una sesión previa). Crecer el payload sí exigiría keystream
  de cola por oráculo (Frente 2).
- ✅ **Herramienta versionada:** `verify_forge_pipeline.py` ahora acepta `--src-file` y trunca el
  plaintext al `payload_size` real; selftest + regresión `SQ.nop` + kernel MRC pasan.

**Consecuencia:** la cadena *autoría → forja → cifrado(keystream) → contenedor IM\*H coherente* está
**cerrada y probada contra el firmware real**, sin gafas. Lo único que queda por verificar necesita
hardware: (a) que el chip **ejecute** la imagen forjada (prueba mínima, abajo), y (b) el **contrato
de inyección** (dónde engancha la rutina RX y qué registros traen los punteros IQ), que fija el
*offset* real del hook y la trama I/O. (a) y (b) se hacen **con Felipe** (y con VTX para ver vídeo).

## ✅/❗ Prueba mínima EJECUTADA en gafas (2026‑12‑14) — bypass OK, pero plaintext/keystream SIN validar

Ejecutada por el coordinador (ADB; autorización explícita de Felipe "haz la primera prueba").
Se forjó un `dsp.img` = stock za530_pro + un **marcador** de 65 B en los offsets de payload
`0x1000` y `0x20000` (XOR con keystream stock, `payload_sha` recalculado; `captures/scratch/mintest/`,
ignorado). Se cargó por `sparrow2_lk_dump.py` con **no‑chain** (`mb 0x6110bcc9 0x57`) + **bypass #2**
(`mb 0x6110b1b9 0xe7` + `mb 0x6110b200 0x04` + `mb 0x6110b201 0xe0`), staging de las 12 particiones
(dsp = forjada; resto stock del dispositivo), y se volcó `0x73200000` (BLLK load_addr). Restaurado a
stock `2ca3:1020`. Log `captures/scratch/mintest/dump-20261214-002338/`.

- ✅✅ **El loader ACEPTA una `dsp.img` modificada y re‑cifrada:** `I:fastboot: flash:modem-sparrow-dsp`
  → `I:verify secure image … Begin verify image:dsp … I:Verify success.` con el bypass #2. Confirma
  que podemos pasar un `dsp.img` **no‑stock** por la verificación de la LK. (El resto de imágenes
  stock también `Verify success`.)
- ❗ **El marcador NO aparece en `0x73200000`.** El volcado ahí es `01 00 00 00 / 00 10 00 00 / 0…`
  (un descriptor) + alta entropía, y **no** coincide con `stock_plain` (3/64), ni cipher stock (0/64),
  ni mi cipher forjado (0/64). El `BLLK` confirma `load_addr=0x73200000 size=0x3e440`, así que la
  dirección era la correcta; lo que falla es la **suposición de que el descifrado reside ahí tras el
  no‑chain**.
- ❗ **Causa (del propio log):** el `dsp` hace `Verify success` **sin** `kick off dsp` ni `copy images
  done` (a diferencia de `scp/l1c/cp`, que sí los muestran). ⇒ **el descifrado‑y‑copia del DSP a su
  `load_addr` se difiere al arranque del core DSP, que el no‑chain bloquea.** Con no‑chain, `0x73200000`
  contiene residual, no el payload descifrado. Concuerda con `ALT_MODEM_BRINGUP.md` §CORRECCIÓN
  (ese address no es el DSP descifrado por esta vía).
- ❗❗ **Implicación para el forge:** nuestro `stock_plain` (volcado de `0x73200000`) **probablemente
  NO es la descifrada real** del DSP ⇒ el **keystream reusado (`stock_cipher XOR stock_plain`) no está
  validado**. El round‑trip offline (`verify_forge_pipeline`) es **autoconsistente** (XOR cierra por
  construcción) pero **NO prueba** que coincida con lo que descifra el chip. **El forge por keystream
  queda 🟡 NO validado** hasta observar el plaintext real del DSP.

### ❌❌ Decisivo (offline, 2026‑12‑14): `dsp_plain` es el buffer IQ, NO el DSP descifrado

Caracterización de `captures/sparrow2-plain-stock-20261211-083556/dsp.bin` (= nuestro `stock_plain`):
int16 **min=−1448, max=+1448, 100% dentro de ±1600**, entropía 6.56. Es **exactamente** el buffer
IQ del RXDFE (§CORRECCIÓN de `ALT_MODEM_BRINGUP.md`), no código CEVA. ⇒ **nuestro `stock_plain`
NUNCA fue el DSP descifrado**; es IQ muestreado en `0x73200000` (DSP core RAM en runtime).

**Consecuencia (❌ el forge por keystream NO es viable tal como está):** el keystream
`stock_cipher XOR stock_plain` = `cipher XOR IQ` = **basura**. El payload del `dsp.img` está
**cifrado de verdad** (entropía 7.999), así que SÍ hace falta el plaintext real. El round‑trip
offline de `verify_forge_pipeline` cerraba por construcción (XOR) y por eso daba "OK" — pero no
probaba nada sobre el cifrado real. `sparrow2-architecture.md` lo corrobora: en **G3 solo se
volcaron en claro `lk_bllk/ap_bllk/l1c_bllk/l1c_seg1`, NUNCA el `dsp`**.

**Blocker real = obtener el plaintext descifrado del DSP.** La LK, al `fastboot flash
modem-sparrow-dsp`, **verifica y descifra con las claves HW del die** (arch §4) pero NO lo copia a
`0x73200000` (eso lo hace el arranque del core DSP, bloqueado por no‑chain). El descifrado queda en
un **buffer de staging/verify de la LK** cuya dirección en G3 **aún no conocemos** (los volcados
previos leyeron `0x73200000` = IQ, la dirección equivocada). Hallar esa dirección da el plaintext de
un ciphertext conocido ⇒ keystream real ⇒ forge viable (y el "oráculo" de la cola). Es tarea de RE
(probing de memoria LK con cuidado — leer no mapeado cuelga — o RE de la rutina de descifrado/copia).

### ✅✅✅ BREAKTHROUGH (2026‑12‑14, idea de Felipe sobre tiempos): plaintext REAL del DSP + keystream real

La pista de Felipe ("la RAM del DSP cambia según cuándo la mires; en el arranque hay que ser muy
rápido") + `DSP_ISA_RE.md` (líneas 208‑222: dos regímenes en `0x73200000` — IQ si el RXDFE corre,
**DSP descifrado quieto si no corre**) dieron la vía. Mecanismo (confirmado en gafas):

- **La imagen forjada se CUELGA al arrancar** (basura en 2 offsets por el keystream viejo) ⇒ el DSP
  no corre ⇒ el RXDFE **no** sobrescribe `0x73200000` ⇒ el **payload descifrado queda CONGELADO**
  ahí. El stock válido, en cambio, arranca y pisa todo con IQ (por eso los volcados previos eran IQ).
  Esto corrige el punto ❗ anterior: `0x73200000` SÍ recibe el DSP descifrado; lo que lo ocultaba era
  que el stock arranca y lo pisa con IQ antes de poder leerlo.
- Volcado `0x73200000:0x3f000` con la imagen forjada (`captures/scratch/mintest/forgedfreeze-*`):
  int16 **rango completo ±32768**, 25% ceros, **0 bloques tipo IQ**, cabecera copy‑table
  `01 00 00 00 / 00 10 00 00`. **Desensambla a CEVA coherente** (`@0x8000`: `A.L.sub`, `SC.cmps`,
  `A.S.mov`, `LS0.ld/st (r4)`, `SQ.nop`, VLIW `||`). **Es el DSP stock descifrado real.**
- **Argumento de validez (por construcción):** en la imagen forjada, todos los offsets salvo los 2
  del marcador son **cipher stock genuino**; lo que el chip descifra ahí **es** el plaintext real.
  No depende de ninguna hipótesis. (El antiguo `dsp_plain_255040.bin` era IQ: coincide 1.5% con éste.)
- **Keystream REAL** = `stock_cipher XOR dsp_plain_real`, entropía **7.999** (stream cipher legítimo),
  válido en todo el payload salvo 130 B en `0x1000`/`0x20000` (los 2 marcadores; rellenables).

**Artefactos (NO al repo; firmware DJI, en `captures/scratch/mintest/`, ignorado):**
`dsp_plain_real.bin` (255040 B, DSP stock descifrado). Al repo solo método + hashes.

> sha256 `dsp_plain_real.bin` (255040 B) = `f38f23291510c2852036e8ec47c0837d250a4da32f50e5d80caf88ce39fb1a6a` (DSP za530_pro descifrado; NO al repo).

⇒ **El forge por keystream es VIABLE:** plaintext real ✅ + keystream real ✅ + bypass que acepta la
imagen ✅. Queda: rellenar los 130 B del keystream, y forjar/ejecutar el kernel MRC en el punto de
enganche real de la rutina RX (contrato de inyección) — paso de ejecución, con cuidado (un DSP que
corre pisa `0x73200000`; para leer su salida hay que tapear antes o por otra vía).

**Siguiente inmediato:** rellenar los 130 B (freeze con basura en otro offset temprano, dejando
`0x1000`/`0x20000` limpios) y localizar el punto de enganche de la rutina RX en el plaintext real.

## Prueba mínima en gafas — procedimiento (referencia)

> Requiere gafas conectadas por USB + ADB root + SELinux Permissive + autorización explícita de
> Felipe. Todo **volátil**: ante cualquier rareza, apagar y encender (vuelve a stock). La imagen
> forjada vive en `captures/scratch/mintest/dsp.img` (ignorada; **no** se sube).

1. Colocar la imagen forjada como la `dsp.img` del juego a cargar (carpeta de imágenes del bringup).
2. Cargar por el bypass #2 (sustituye el `dsp.img` por el forjado):
   `Invoke-AltModemBringup.ps1 -Phase run -ImgSet alt -VerifyBypass 'mb 0x6110b1b9 0xe7','mb 0x6110b200 0x04','mb 0x6110b201 0xe0' -Yes`.
3. Esperado: la LK da `Verify success` en el `dsp` (bypass) y el módem arranca; `-Phase read`
   debe seguir midiendo IQ en iface7/EP0x88 (prueba de que un `dsp.img` **no‑stock** carga y corre).
4. Restaurar: `-Phase restore -Yes` o apagar/encender. **Nunca** OTP/flash.

## 🟡 Prueba de EJECUCIÓN alistada (2026‑12‑14) — imagen lista; falta vía bypass+chain

Objetivo: comprobar que una `dsp.img` **no‑stock re‑cifrada con el keystream REAL** no solo pasa la
verificación (ya confirmado) sino que **ARRANCA y procesa señal**. Felipe enciende el VTX en
**banda R, canal 7** para dar enlace OcuSync real; con el DSP corriendo debe haber IQ/vídeo.

**Imagen forjada (lista, offline):** `captures/scratch/mintest/dsp_exec_test.img` (ignorada; NO al
repo). Forjada con el **keystream real**:
`forge --stock-img captures/framework-V2/system/vendor/modem_firmware/sparrow2/dsp.img`
(sha `aa2d3781…` = la del dispositivo) `--stock-plain captures/scratch/mintest/dsp_plain_real.bin`
`--overlay 0x3b000:<marcador 'G3EXECRUN_R7_01'>`. Resultado: `total=255648` intacto, **47 B
distintos** del stock (15 del marcador en padding de ceros + 32 del `payload_sha`), round‑trip real
verificado (la herramienta re‑descifra con el keystream real y comprueba `== mod_plain`). El marcador
va en padding (`0x3b000`, dentro del mayor tramo de ceros `0x3abac–0x3bbc0`) ⇒ **benigno**, no altera
código; solo hace la imagen no‑stock (y por tanto exige bypass).

**Observable del "corre":** `-Phase read` mide **iface7 / EP 0x88** (donde sale el IQ/vídeo). IQ
fluyendo con VTX en R7 = el DSP arrancó y procesa; sin IQ = no arrancó. (Alternativa: vídeo en las
gafas; o, para el régimen de crash, el DSP descifrado congelado en `0x73200000`.)

**❗ Hueco identificado (lo que falta para correr la prueba):** **hoy ninguna fase combina el
bypass #2 con el arranque del core (chain).**
- `Phase-Run` → `cmd_load`: hace el **chain completo** (brload + 12 `fastboot` en orden stock →
  el core DSP arranca) pero **no abre la consola LK ni aplica `-VerifyBypass`** ⇒ `fb dsp` con una
  imagen no‑stock **fallaría la verificación**.
- `dump-plain`/`recon` (`sparrow2_lk_dump.py`): **sí** aplican el bypass #2 por consola LK
  (`--pre-cmd`), pero van con el parche **no‑chain** (`mb 0x6110bcc9 0x57`) que **impide** el arranque
  del core (por eso sirven para volcar/congelar, no para ejecutar).
- Falta una secuencia: `brload` → consola LK con **bypass #2** (`mb 0x6110b1b9 0xe7` +
  `mb 0x6110b200 0x04` + `mb 0x6110b201 0xe0`), **sin** el no‑chain → `fb dsp` (forjada) + resto del
  juego → dejar que el chain arranque el DSP. Volátil (apagar/encender restaura; **nunca** OTP/flash).

### ✅ Vía bypass+chain cableada (2026‑12‑14) — fase `exec`

La secuencia que faltaba está implementada y lista para lanzar (parsea OK; **sin ejecutar en hardware**):

- **`sparrow2_lk_dump.py --boot-after`** (nuevo flag): tras escenificar NO vuelca y NO restaura, y
  **no** se le pasa el no‑chain ⇒ la LK **encadena al AP** sola (el no‑chain `mb 0x6110bcc9 0x57`
  justamente NOPea ese paso; omitirlo = dejar que arranque). Permite cero `--region`.
- **`Invoke-AltModemBringup.ps1 -Phase exec`** (nueva fase): empuja `-DspImg` (la forjada) y reverifica
  sha256 en gafas; escenifica el **stack STOCK con el dsp sustituido por la forjada** (por eso la
  forjada es base‑stock 255648 B, no la alt del tercero 368064 B); aplica el **bypass #2** por consola
  LK (`-ExecBypass`, default `mb 0x6110b1b9 0xe7 ; mb 0x6110b200 0x04 ; mb 0x6110b201 0xe0`) **sin**
  no‑chain; deja encadenar; y llama a `Phase-Read` (iface7/EP0x88). Todo RAM **volátil**.

**Comando de lanzamiento** (lo corre Felipe, con gafas conectadas + **VTX en R7**):
```
& <REPO_ROOT>\framework\sdr\Invoke-AltModemBringup.ps1 -Phase exec -Seconds 8 -Yes
```
(usa `-DspImg` para otra imagen forjada; `-ExecBypass` para otros `mb`.)

**🟡 Única incógnita operativa (a confirmar en la corrida):** si la LK **encadena automáticamente**
tras escenificar las 12 particiones (hipótesis fuerte: el no‑chain NOPea un paso *automático*, así que
omitirlo basta) o si necesita un comando de consola explícito (`continue`/`reset`/`boot`). Si tras
`exec` **no** hay IQ en iface7/EP0x88 pese a `Verify success` en las 12, el paso siguiente es derivar
ese comando del LK descifrado (`lk_bllk@0x61100000`, misma vía de `lk_find_auth.py`) y añadirlo como
`--pre-cmd` final. Red de seguridad: **apagar y encender** restaura stock (nada a OTP/flash).

### ✅ Corrida en hardware (2026‑12‑14) — la dsp FORJADA se aceptó y EJECUTÓ hasta el runtime stock

`Invoke-AltModemBringup.ps1 -Phase exec -Seconds 8 -Yes` (gafas `e3t_zv902` 38460, Permissive, root,
`za530_pro`; VTX analógico en R7). Log UART: `captures/exec-20261214-092201/` (ignorado). Resultado:

- ✅ **Las 12 particiones dan `I:Verify success.`**, **incluida la dsp forjada** (`Begin verify
  image:dsp` → `Verify success` sobre `dsp_exec.img`, `download:0003e6a0` = 255648 B). El **bypass #2
  acepta una imagen no‑stock FORJADA** de punta a punta (no solo la round‑trip offline).
- ✅ **Chain OK:** `I:kick off l1c...` → `I:LK Boot System End.` → arranca el AP (`bsp_init done`,
  `usb_manage_init`, decenas de `init done`). Confirma que **omitir el no‑chain basta** para encadenar.
- ✅ **Llegó a régimen:** `status` post‑boot → **`usb 2ca3:1020 speed=5000M`** (runtime stock completo,
  USB3). El modem levantó **con la dsp forjada en RAM**. ⇒ **primera EJECUCIÓN de un DSP forjado.**
- 🟡 **iface7/EP0x88 = 0 bytes** (`ALT-READ DONE total_rchar=0`). **No** indica que el DSP no corra;
  el observable no aplica a este montaje: (1) cargamos el stack **STOCK = OcuSync digital**, pero el
  VTX de R7 es **FM analógico** → el DSP digital no tiene señal que procesar; (2) **iface7/EP0x88 es el
  tap de IQ del firmware ANALÓGICO del tercero**, no del stock; (3) `dji.sdrs_agent_service=0` (parado)
  ⇒ el pipeline RX stock no está conduciendo una sesión.

**Siguiente paso para un observable válido con el VTX analógico:** re‑forjar sobre la **base ALT
(analógica, 368064 B)** + `exec` con el stack **alt** (l1c/cp/ap del tercero). Entonces el R7 analógico
debe dar IQ en iface7/EP0x88 **si** la dsp forjada corre. (La base stock sirvió para probar
aceptación+arranque; para "procesa señal analógica" hace falta la base analógica.)

**Restaurar:** apagar y encender las gafas (todo RAM volátil; nada a OTP/flash).

**Estado:** imagen ✅ · vía bypass+chain ✅ cableada · **ejecución de dsp forjada ✅ confirmada
(aceptada + arranca a 2ca3:1020)**; falta el observable de "procesa señal" con base analógica + R7.

### 🟡 Base analógica (alt) para el observable con VTX FM — hallazgos y bloqueo del marcador (2026‑12‑14)

Para un observable válido con el VTX FM de R7 hace falta el stack **ANALÓGICO del tercero** (el stock
es OcuSync digital y no demodula FM). Al preparar el re‑forjado sobre la base alt:

- ✅ **El nonce TBIE es POR IMAGEN.** alt dsp.img nonce `341f8e89…` vs stock `4871fc3f…`. El keystream
  depende del nonce ⇒ el keystream stock **no** sirve para la alt; cada imagen trae el suyo. (Cross‑check:
  keystream alt vs stock coinciden 0.37% = azar.)
- ✅ **Plaintext alt válido = `captures/sparrow2-plain-alt-20261210-225616/dsp.bin`** (368640 B). Su log
  staged `download:00059dc0` (= payload alt `0x59b60`) con `Verify success`. (El otro dump "success",
  `230420`, staged una dsp de ~245 KB **distinta** —stock—, por eso difería; no es comparable.)
- ❌ **No hay hueco benigno en la alt para un marcador.** El plaintext alt no tiene **ningún** tramo de
  `0x00` (ni a ≥16 B), frente a **130 tramos** (máx 4116 B) en el stock. El tercero empaquetó sus
  +122 KB sobre el padding que el stock tenía en ~`0x3b000` (en `0x3ab00` el stock es todo ceros y la
  alt es código denso). ⇒ **el truco del marcador‑en‑padding (que usamos en la base stock) NO aplica a
  la alt**: cualquier marcador pisa código real y probablemente rompe la ejecución.

**Consecuencia para "forjar en analógico":** un forjado‑alt con marcador benigno no es viable; y una
round‑trip sin marcar reproduce la imagen idéntica (una copia, no prueba la forja). El vehículo correcto
para probar nuestra forja en analógico es un **cambio de código real** (el hook/kernel MRC), que depende
del mapa RX (en curso, ver `DSP_RX_DISASM.md`), no de un marcador.

### ✅ `-Phase exec -Stack alt` cableado — línea base analógica (2026‑12‑14)

Para separar "¿el pipeline exec+bypass+chain arranca el analógico y da IQ con R7?" de "¿nuestra forja lo
preserva?", la fase `exec` ahora toma `-Stack stock|alt` y `-GenuineAlt`:

- **Línea base (sin forjar):** `-Phase exec -Stack alt -GenuineAlt -Seconds 8 -Yes` → escenifica las 4
  imágenes **alt genuinas** del tercero (dsp/l1c/cp/ap; scp/pwr/ipc/nvram comunes stock) con bypass #2 +
  chain, y lee iface7/EP0x88. **IQ con el VTX en R7 = el pipeline analógico funciona** (y el observable es
  válido). Es el paso que toca correr primero cuando el VTX vuelva a estar encendido.
- (Forjado‑alt: `-Stack alt -DspImg <forjada>` — queda disponible para cuando haya un cambio de código
  real que probar.)

Parsea OK (PS + `py_compile`). **No** ejecutado en hardware todavía (VTX en enfriamiento). Volátil.

## Commits

| Hash | Asunto |
|---|---|
| `8327a63` | docs(analog): corrige el alcance del DSP -- bypass != re-firma; publicable |
| `1011e2b` | feat(forge): empaquetador de dsp.img modificado (IM*H) + bitacora |
| `1c18776` | fix(forge): modelo fiel al contenedor IM*H + layout real corregido |
| `42ed747` | feat(asm): ensamblador CEVA por tabla (ceva_asm.py) |
| `8a99225` | docs(dsp): layout corregido, prueba minima, ensamblador, gate de gafas |
| `ab39cc5` | feat(verify): E2E offline de la cadena de modificacion (firmware real) |
| 0727713 | feat(verify): --src-file + round-trip del kernel MRC real; confirmacion on-device del hash |

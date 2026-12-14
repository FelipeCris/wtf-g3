# DSP_MOD_FUNDAMENTO — fundamento del DSP del Sparrow2 y de cómo modificamos su firmware

> **Qué es este documento.** La base técnica, citada y reproducible, de todo el frente
> del DSP: (1) cómo funciona el DSP del módem, (2) cómo construimos el desensamblador de
> su código, (3) cómo pensamos **mezclar las señales aprovechando el procesamiento interno
> del DSP** para que salgan imágenes ya procesadas, y (4) el **mecanismo para cargar un
> firmware de DSP modificado**, bien fundamentado paso a paso.
>
> **Originalidad (el punto de Felipe, 2026‑12‑12).** Esto es **investigación propia,
> reproducible**: desensamblado por tablas públicas aplicadas a *nuestras* capturas,
> análisis *nuestro* de la señal, y un empaquetador *nuestro*. El artefacto final puede
> *parecerse* al de otros porque parte del mismo firmware stock de DJI y del mismo chip —
> pero es reconstruido desde cero con método propio, no la copia y entrega de un archivo
> ajeno. **Publicable:** método, análisis y nuestro código/herramientas. **No publicable:**
> la imagen de firmware (stock de DJI o la modificada, que injerta código de DJI) —
> modelo WTFOS: se entregan parches y tooling, no blobs. Ver `ANALOG_PIPELINE_DECISION.md` §5.
>
> **Convención de rigor:** ✅ confirmado (con evidencia local) · 🟡 hipótesis/parcial ·
> ❌ descartado. Las rutas citadas son locales e ignoradas por git (firmware/tablas no suben).

---

## 1. Cómo funciona el DSP del Sparrow2 (substrato de señal)

La señal de vídeo cruza **dos chips** por USB 3.0: el módem **Sparrow2** (RF · RXDFE ·
**DSP CEVA‑X1622/XC + L1C** · Cortex‑M7 de control) y el SoC **Exynos 9810** de las gafas
(A53 · decoder HW H.265 · compositor + panel). Dentro del módem:

- ✅ **RXDFE → IQ en SHARERAM.** El front‑end entrega muestras **I/Q a 15.36 MS/s** por DMA
  a SHARERAM. Lo medimos directamente: `0x73200000` contiene, en runtime, un buffer IQ vivo
  (int16 acotado **±1448**, varias cadenas intercaladas, autocorrelación lag‑24 ≈ −0.995,
  idéntico en stock y tercero). `DSP_ISA_RE.md` H1–H3, H8; corroborado por Cloud‑121
  (`RXDFE → SHARERAM 0x731d8000`, `CMD_IQ_CAPTURE` I/Q 15.36 MSPS).
- ✅ **Dos cadenas complejas (diversidad).** El anillo IQ se lee como **[A_I, A_Q, B_I, B_Q]**
  (ANT2+ANT3) ⇒ dos antenas combinables por **MRC** (producto conjugado ponderado por
  `|A|²/|B|²`, +3–6 dB SNR). Memoria `iq-tap-rxdfe-2-cadenas`; `ANALOG_MRC_DSP.md`.
- ✅ **El `load_addr 0x73200000` del `dsp.img` es un *staging*.** El módem lee ahí la imagen
  **cifrada**, la **descifra en el chip** a la PM privada del DSP, y luego reutiliza
  `0x73200000` como buffer IQ del RXDFE. Por eso un volcado *tras* el boot ve IQ, no código;
  el código descifrado solo se ve con **stage parcial** (cargar hasta `dsp`, sin `l1c/cp/ap`),
  antes de que el RXDFE pise la región. `DSP_ISA_RE.md` H4, H9.
- ✅ **El DSP es un procesador de señal VLIW**, no un micro de control: sus idioms son
  MAC (`A.M0/M1.mac3/mpy/mad`), bucles hardware (`SQ.bkrep`), buffers circulares
  (`LS0.modr`), escalado de acumuladores (`A.S.clr{rnd}`, `SC.shifts`). `DSP_CEVA_TOOLKIT.md` H4.

**Consecuencia:** el DSP es la pieza que convierte IQ crudo (demasiado para el USB:
122.88 MB/s) en una señal ya **demodulada** y barata de transportar. Demodular **arriba**
(en el módem) es lo que da la **menor latencia** (~1–2 ms; tabla §1 de `ANALOG_PIPELINE_DECISION.md`).

---

## 2. Cómo construimos el desensamblador de su código

El muro histórico era "VLIW CEVA propietario, sin desensamblador público". Cayó así:

- ✅ **Tablas de decodificación por fuerza bruta (seewa‑eks de fxsheep).** Enumeración del
  parcel de 16 bits (`insn_16.txt`, 65536 entradas) y muestreo del espacio de 32 bits
  (`insn_32_0x100.txt`, granularidad 0x100). Reglas: parcel LE; entrada `undef 0xVVVV0000`
  ⇒ mitad alta de una instrucción de 32 bits; el `||` (VLIW) viene horneado en la entrada de
  16 bits. `DSP_CEVA_TOOLKIT.md` H1 y "Nota de framing".
- ✅ **Herramienta propia:** `framework/sdr/dsp_re/ceva_disasm.py` — lookup puro contra esas
  tablas, **solo lectura**, sin dependencias propietarias (el wrapper NXP SPF2 se descartó:
  requiere `cevaxasmsrv.dll` de pago y apunta a otro core). `DSP_CEVA_TOOLKIT.md` H2–H3.
- ✅ **Ancla y validación:** NOP = `0x3ca0` (`SQ.nop`) casa byte a byte con nuestro firmware;
  y el **runtime stock de DJI** desensambla **coherente** (prólogos `LS0.pushd`, `SQ.call/ret`,
  tabla de thunks) — eso no sale con la ISA equivocada. Cobertura 87–95% a nivel mnemónico.
  `DSP_CEVA_TOOLKIT.md` H3.
- ✅ **Identificación del core con respaldo propio:** familia **CEVA‑X/XC, perfil X1622**
  (toolchain FishSemi/NuttX `-TARG:arch=cevaxc5`). **Nuestra evidencia supera la del
  investigador:** él solo tenía el NOP aislado y declaraba "compatibilidad con S2 no
  establecida"; nosotros desensamblamos coherentemente stock **y** tercero ⇒ compatibilidad
  **verificada a nivel mnemónico**. `DSP_CEVA_TOOLKIT.md` H5.
- 🟡 **Límite honesto (precisión de operandos):** la tabla de 32 bits muestreada a 0x100 deja
  inmediatos/offsets/algún registro **aproximados** (se anota `; +low8=0xNN`). Caracterizar el
  algoritmo (clases de operación, estructura de bucles) es fiable; **reconstruir taps/coeficientes
  exactos no**, solo con la tabla. Se levanta con **TRACE32 PowerView** (ISS CEVA‑X x1622,
  descargado y verificado MD5 por Felipe; requiere su licencia). `DSP_CEVA_TOOLKIT.md` H4, H7–H8.
- ✅ **Ensamblador propio (inverso del desensamblador):** `framework/sdr/dsp_re/ceva_asm.py`
  invierte la tabla `insn_16` → mapa exacto *texto → valor de 16 bits*. Round‑trip real contra la
  tabla: **36.229 mnemónicos de 16 bits distintos** ensamblan a un encoding que re‑desensambla
  idéntico (100% por construcción); 20.803 encodings son redundantes (anotado para reconstrucción
  byte‑exacta). Las de 32 bits se emiten con `.word` crudo hasta tener TRACE32. Es la herramienta
  para **escribir nuestro propio código de DSP** (§3).

**Reproducible:**
```bash
python -I framework/sdr/dsp_re/ceva_disasm.py \
  --bin captures/dsp-plain-stock-predsp/dsp_plain.bin --start 0x500 --len 0x80
python -I framework/sdr/dsp_re/ceva_disasm.py --bin <dsp.bin> --start <off> --len <n> --stats
```

---

## 3. Cómo vamos a mezclar las señales aprovechando el procesamiento interno del DSP

**Objetivo:** que el DSP combine las dos cadenas y demodule *dentro* del chip, de modo que
por el USB salga una imagen **ya procesada** (no IQ crudo). Aprovechamos los bloques internos
que ya identificamos en §1/§2:

- ✅ **MRC de 2 antenas** con los motores **MAC** (`A.M0/M1.mac3`, `mpy`, `mad`): producto
  conjugado A·B* ponderado por energía, combinando `[A_I,A_Q]` y `[B_I,B_Q]` del anillo RXDFE.
- 🟡 **Demod FM → luminancia/CVBS** con **FIR/correlación** desenrollada (`bkrep` + `modr`
  sobre buffers circulares) y escalado por acumulador (`A.S.clr{rnd}`, `SC.shifts`). Es la
  "firma clásica de filtrado FIR" que ya vimos en el núcleo del tercero (`DSP_CEVA_TOOLKIT.md`
  H4) — nosotros la **reimplementamos** desde el análisis de la señal, no copiando sus bytes.
- ✅ **Salida ya procesada por SHARERAM:** el resultado se deja en el buffer compartido que el
  AP/L1C exponen por IPC (`DA_AP_2_DSP`, `da_dsp_ipcrecv`; `DSP_ISA_RE.md` H4), de donde el
  camino de vídeo lo recoge. En nuestra variante, además, la composición final sale por el
  **plano VOP de hardware** de las gafas (0% CPU en escalado) — `framework/sdr/dji_vop_display.c`.

> **Nota de rumbo.** La ruta de **producto** adoptada sigue siendo demod **FM/MRC en el
> Cortex‑M7** (`fm_m7`, menor riesgo, ya con tests host) — `ANALOG_PIPELINE_DECISION.md` §2.
> La vía **DSP‑modificado** de §4 es el frente de **máxima prestación** (latencia ~1–2 ms) y
> de investigación: misma mezcla de señales, pero ejecutada en el DSP. Ambas comparten el
> mismo análisis de §1–§3.

---

## 4. El mecanismo para cargar un firmware de DSP modificado (bien fundamentado)

Tres piezas independientes, cada una verificada:

### 4.1 Cargar sin firma válida — *bypass* de verificación de la LK (volátil, RAM)
- ✅ El módem verifica **RSA‑3072 (PRAK)** + checksum en la LK. **Re‑firmar es imposible**
  (clave privada de DJI) y **tocar OTP/reflash = brick** (clave TBIE en OTP, inaccesible).
  Memoria `tbie-otp-callejon-y-brick`; `SEALED_OBJECT_RE.md`.
- ✅ **No hace falta re‑firmar:** se **neutraliza la verificación en RAM por UART** (volátil,
  se restaura apagando/encendiendo). Candidato #2 **quirúrgico** (deja fluir el descifrado):
  `mb 0x6110b1b9 0xe7` (beq→b, firma) + `mb 0x6110b200 0x04` / `0x6110b201 0xe0` (cbz→b,
  checksum). Reproducido end‑to‑end: las 4 imágenes dan `Verify success` y el payload se
  descifra real (no basura). `ALT_MODEM_BRINGUP.md` ("Candidato #2 CORRECTO"); `LK_BYPASS_PATCH.md`.
- ❌ Candidato A (forzar epílogo) **no sirve**: pasa la verificación pero **salta el descifrado**.

### 4.2 Cifrar sin la clave — el chip como **oráculo**
- ✅ TBIE se comporta como **cifrado de flujo por posición** ⇒ `cipher = plain XOR keystream`.
  Verificado: dos imágenes del mismo nonce cumplen `cipher_A[i]==cipher_B[i]` donde
  `plain_A[i]==plain_B[i]` (`ciphertext‑diff == plaintext‑diff`). `DSP_ISA_RE.md` H5;
  `framework/sdr/dsp_re/xor_recon.py`.
- ✅ **Keystream base (offline):** `ks = stock_cipher XOR stock_plain`, con el `stock_plain`
  volcado por §4.1 (stage parcial). Cubre toda la longitud del DSP stock.
- ✅ **Keystream de cola (oráculo):** para payload mayor que el stock no hay keystream base;
  con la firma bypasseada el módem **descifra cualquier ciphertext** que le demos → volcamos la
  RAM en claro y recuperamos `ks` en cualquier posición. Es la misma capacidad que usamos para
  los volcados. Memoria `tercero-analogico-dsp-propio` (Hallazgo 12); `DSP_ISA_RE.md`.
- ✅ **El nonce/`wrapped_key` (`@0x30`) se conserva del stock**: es la clave del cifrado en el
  chip; cambiarlo haría que el módem descifre a basura. No es parte de la *firma* (eso lo cubre
  §4.1), es parte del *cifrado*. `ALT_MODEM_BRINGUP.md` ("reúso de keystream, NO la firma").

### 4.3 Re‑empaquetar el contenedor IM*H — `forge_dsp_img.py`
- ✅ `framework/sdr/dsp_re/forge_dsp_img.py` (offline, stdlib, `-I`): **fiel al contenedor** —
  parte del `.img` stock íntegro y solo reescribe los bytes de cipher que cambian; al crecer
  corrige `total@0x08`, su **espejo `@0x1c`** (no es load addr), `payload_size@0x18`, el `size`
  de la entrada **`BLLK`** (donde vive la dir. de carga `0x73200000`) y `payload_sha@0xA0`
  (SHA‑256 del payload cifrado). Payload hasta EOF (sin trailer). Formato IM*H en `DSP_FIRMWARE_FORGE.md`.
- ✅ **Garantías:** round‑trip (re‑descifra su salida y comprueba `== mod_plain`) y **aborto
  claro** si falta keystream de cola (no fabrica una imagen que el chip descifraría a basura).
  **Autotest offline verde** (`--selftest`, 4 casos), sin tocar firmware ni hardware.

### 4.4 Flujo completo (reproducible)
1. Volcar `stock_plain` del DSP (stage parcial + bypass #2): `Invoke-AltModemBringup.ps1 -Phase dump-plain`.
2. Escribir/ensamblar nuestra modificación del plaintext (base stock + nuestra cadena de §3).
3. Si el payload crece, recuperar el **keystream de cola** por oráculo.
4. Forjar el `dsp.img`: `forge_dsp_img.py forge --stock-img … --stock-plain … --mod-plain … [--keystream-tail …] --out …`.
5. Cargar en RAM por el bypass #2 (volátil) y probar en gafas (requiere autorización + HW).

---

## 5. Por qué es original y reproducible (no una copia)

- **Entrada:** firmware **stock de DJI** (de la OTA) + **nuestras** capturas descifradas por
  **nuestro** método (bypass + stage parcial). No partimos del archivo del tercero.
- **Proceso:** desensamblado con **nuestra** herramienta sobre tablas públicas; análisis de
  señal **nuestro** (IQ/MRC/FIR medidos en nuestras capturas); empaquetador **nuestro**.
- **Salida:** un `dsp.img` modificado que *puede parecerse* a soluciones de terceros porque
  comparte la base stock y el mismo chip — pero es **reconstruido**, con cada paso documentado
  y reproducible. No se redistribuye ningún blob (ni de DJI ni de terceros).
- **Procedencia clean‑room:** cuando una idea viene de material de terceros (p.ej. the third-party framework como
  fuente de conocimiento interna, o AnalG3N/OpenDJI MIT), se marca la procedencia y se
  **reverifica** en nuestros dumps; no se pegan bytes ajenos. Memorias `clean-room-scope-the third-party framework`,
  `desarrollo-interno-no-opendji`.

---

## 6. Estado y pendientes
- ✅ §1 substrato de señal, §2 desensamblador, §4.1 bypass, §4.2 oráculo, §4.3 forge+autotest.
- 🟡 §3 reimplementación de la cadena de mezcla (depende de precisión de operandos → TRACE32).
- 🟡 §4.2 keystream de cola por oráculo (requiere gafas) y §4.4 prueba de carga en gafas
  (requiere autorización + HW).

## Enlaces
- Decisión de pipeline: [`ANALOG_PIPELINE_DECISION.md`](ANALOG_PIPELINE_DECISION.md)
- Desensamblador/toolkit CEVA: [`DSP_CEVA_TOOLKIT.md`](DSP_CEVA_TOOLKIT.md)
- RE de ISA / IQ / oráculo: [`DSP_ISA_RE.md`](DSP_ISA_RE.md)
- Carga por bypass + volcado: [`ALT_MODEM_BRINGUP.md`](ALT_MODEM_BRINGUP.md)
- Empaquetador: [`DSP_FIRMWARE_FORGE.md`](DSP_FIRMWARE_FORGE.md)

## Commits
| Hash | Asunto |
|---|---|
| `78d6937` | docs(dsp): fundamento consolidado del DSP y del mecanismo de firmware modificado |

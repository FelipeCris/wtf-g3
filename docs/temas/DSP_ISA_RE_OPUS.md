# Bitácora — RE de la ISA del DSP del tercero (Opus 5.5)

> Frente delegado por el coordinador (`DSP_ISA_RE.md` hallazgo 10). Objetivo en orden:
> 1. Estructura del contenedor (header `01 00 00 00 00 10 00 00 ...`).
> 2. Identificar la ISA de la(s) sección(es) de código, con evidencia.
> 3. Caracterizar la cadena FM/CVBS que el tercero añadió/reescribió.
>
> Análisis **estático offline** sobre dos DSP descifrados y verificados estables:
> - stock: `captures/dsp-plain-stock-predsp/dsp_plain.bin` (245760 B).
> - tercero: `captures/dsp-plain-alt-predsp/dsp_plain.bin` (368640 B).
> **Firmware DJI descifrado: NO al repo.** Solo informes/offsets/hashes.
> Scripts: `framework/sdr/dsp_re/*.py`. Herramienta: Python 3.12 (`-I`), capstone 5.0.7.

## Estado
🟡 En curso — estructura del contenedor mapeada; identificación de ISA en marcha.

## Hallazgos

### ✅ Hallazgo A (2026-12-11): secuencia de carga y formato del contenedor (log LK)
Evidencia: `captures/dsp-plain-*/lk_uart_stage.log` (stage parcial hasta `dsp`).
- Orden fastboot: `modem-pub_key → scp → info → amt → pwr → cpnvram → rfnvram → ipc → dsp`.
  Cada imagen (salvo `scp`/`dsp`, que van por `verify secure image`) lleva una **estructura de "cmds"**:
  cabecera con `image_len`, `cmds_len`, `version 1.3`, un `code` (p.ej. `0x4a42`) y N comandos de **copia**
  a direcciones `0x73xxxxxx`/`0x61xxxxxx` (`cmd-addr`/`cpy_addr`). ⇒ el contenedor DJI del módem es un
  **blob con tabla de comandos de copia**, no un ELF.
- El `dsp` stock se descarga como `0x3e6a0` (cifrado+firma) y, descifrado/verificado, queda en
  `0x73200000`. Plano stock = 245760 B (0x3c000); plano tercero = 368640 B (0x5a000).

### ✅ Hallazgo B (2026-12-11): mapa del contenedor del DSP (plano) y punto de divergencia
Herramientas: `framework/sdr/dsp_re/{hdr_dump,struct_map,boundaries}.py` (solo lectura).
- **Cabecera** en `0x0`: `01 00 00 00 | 00 10 00 00 | 00…` → `u32[0]=1` (versión/conteo), `u32[1]=0x1000`.
  Sigue una **tabla de entradas regulares** (cada 0x20 B, offsets 0x28,0x48,0x68,0x88,0xa8…) con la forma
  `1f XX XX 9a` + `00 00 00 f8` (como u32 LE: `0x9aXXXX1f` seguido de `0xf80000XX`). Idéntica en ambos.
- **Regiones (diff stock↔tercero, resolución 256 B):**
  - `0x0000–0x0300` **EQ** (cabecera común).
  - `0x0300–0x0500` **MIX**: primera diferencia real en **0x361**. En stock esta zona está casi a ceros;
    en el tercero está **llena de instrucciones** (p.ej. `a0 3c` repetido, pares `0x9a..`/`0xf8..`).
    ⇒ el tercero **añade una tabla/stub de arranque** aquí que en stock está vacía.
  - `0x0500–0x7200` **EQ** (~27.9 KB, 99 %+ idéntico): **runtime/arranque común del DSP** que DJI stock y
    el tercero comparten sin tocar. **Mejor evidencia de la ISA** (código ejecutable compartido).
  - `0x7300–0x2c400` **DIFF** (~151 KB): el cuerpo principal, **reescrito por completo** por el tercero.
  - Islas **EQ** profundas (`0x2cc00–0x2d500`, `0x2d700–0x2dd00`, `0x39200–0x39500`): **tablas de
    constantes compartidas** (candidatas a LUT/trig/CRC de librería).
- **Entropía (ventana 4 KiB):**
  - stock: cuerpo `0x1000–0x2b000` H≈6.3–7.0 (código); `0x2c000–0x31000` H baja (datos/tablas + ceros);
    **`0x32000–0x36000` H≈7.2–7.8** (bloque de alta entropía: datos empaquetados/tabla densa); colas a cero.
  - tercero: `0x0–0x28000` H≈6–7 (código, igual carácter que stock) y a partir de **`0x29000` H≈2–4**
    con ascii ~30–40 % (**gran región de tablas/coeficientes de baja entropía** — nueva), más un bloque
    de alta entropía `0x4e000–0x52000` (H≈7.2–7.8) y padding a cero.
- **Sin símbolos:** ninguno de los dos tiene strings ASCII legibles (ni "CEVA", ni nombres de función/debug);
  los "strings" son ruido dentro de código/tablas densos. ⇒ imagen *stripped*, sin tabla de símbolos.

### ✅/🟡/❌ Hallazgo C (2026-12-11): veredicto de ISA (sobre el prefijo-código común 0x500–0x7000)
Herramientas: `framework/sdr/dsp_re/{isa_probe,capstone_ruleout}.py` (capstone 5.0.7).
- ✅ **Granularidad/ancho (evidencia del binario):** unidad base **16 bits**; instrucciones predominantes
  de **32 bits** con estructura de **paquete VLIW**. Evidencia:
  - **Autocorrelación de bytes** del prefijo: máximo claro en **lag 4** (+0.18), secundarios en lag 8/12/16
    (+0.10/+0.07/+0.08), lag 2 negativo (−0.12) ⇒ periodicidad de 4 bytes = palabras de 32 bits, agrupadas.
  - **Entropía posicional:** a stride 2 las columnas par/impar difieren (lo 6.25 / hi 6.07) y se repite a
    stride 4 (6.24/6.07/6.23/6.04) ⇒ base de 16 bits; a stride 3 es plana (spread 0.04) ⇒ **no** 24-bit (Xtensa).
  - **NOP/relleno dominante = `0x3ca0`** (16-bit, **10.4 %** de las unidades) y `0xf8000000` (32-bit, muy
    frecuente); en el stub de arranque del tercero (0x361+) el relleno es literalmente `a0 3c a0 3c …`.
  - Campo de opcode **distribuido** (los bytes altos de las unidades de 16 bits se reparten en 0x3c/0xf8/
    0x87/0xb3/0x5c/0x8d/0x9a…), no un opcode-byte fijo tipo RISC ⇒ coherente con DSP VLIW de campos troceados.
- ❌ **Descartadas todas las ISA de capstone y las de tooling público** (prefijo 0x500–0x7000):
  ARM, Thumb, ARM64, MIPS32 (le/be), PPC32, SH, TriCore, **TMS320C64x**, XCORE, RISC-V, SPARC, M68K.
  Razones: (a) ninguna desensambla de forma **coherente** — cobertura con muchos huecos en 27 KB que
  deberían ser código limpio (p.ej. C64x cov 65 %/2373 huecos; THUMB 95 % pero por ser codificación densa
  de 16 bits que "traga" casi cualquier patrón); (b) **ninguna tiene `0x3ca0` como NOP** (Thumb `bf00`,
  ARM `e1a00000`, MIPS `0`, SH `0009`, PPC `60000000`, C64x `0`). Xtensa descartado por lo de 24-bit.
- 🟡 **Familia (hipótesis, externa, no verificable offline):** **DSP VLIW propietario**. La atribución a
  **CEVA-XC** (Cloud-121 `KNOWLEDGE_BASE.md`, "[I, high confidence]" por linaje, sin teardown) es
  **coherente** con lo medido (VLIW propietario 16/32-bit, sin desensamblador público), pero **no se puede
  confirmar el nombre** por falta de mapa de opcodes/toolchain público para cotejar. **Confianza:
  "VLIW propietario de DSP" = ALTA; "CEVA-XC específicamente" = BAJA-MEDIA (externa, sin verificar).**

### ✅ Hallazgo D (2026-12-11): qué añadió/reescribió el tercero (cadena FM/CVBS)
Herramienta: `framework/sdr/dsp_re/classify.py` + muestreo int16/float32/u32 (solo lectura).
- **Solo comparte el prefijo-runtime** `0x0–0x7200` (~29 KB) con el stock. El **stub en `0x361`** es
  **nuevo** en el tercero (en stock esa zona está a ceros): una pequeña tabla/arranque con instrucciones
  (`a0 3c` de relleno + pares `0x9a..`/`0xf8..`). Primera diferencia real byte a byte = `0x361`.
- **Cuerpo de código reescrito por completo** (0x7300 en adelante, 3 % idéntico al stock). El código del
  tercero **se extiende mucho más** (hasta ~`0x48000`) y hacia el final está **cada vez más relleno de NOP**
  (`0x3ca0` entre 16 % y 71 % por bloque de 4 KiB en `0x29000–0x48000`) ⇒ rutinas nuevas colocadas con
  alineación/padding, típico de código VLIW añadido. El stock es **más denso** y su código acaba en ~`0x2b000`.
- **Datos nuevos reales localizados:**
  - **LUT suave en ~`0x52000`**: rampa monótona decreciente (`6177, 6154, 6130, …`, paso ≈ −24, tirada
    decreciente de 449 int16). Candidata a curva de **ganancia/deénfasis/ventana** del demod. ✅ es tabla, no código.
  - **Blob de alta entropía `0x4e000–0x52000`** (~16 KB, H≈7.7, ~1 % ceros): **estructura no determinada**
    offline. ❌ **descartado** que sea coeficientes float32 (al interpretarlo como float32 da denormales/
    basura incoherente). El stock tiene un blob análogo (menor) en `0x32000–0x36000`. 🟡 Rol sin confirmar
    (posible secuencia de scrambling/interleaver/constantes empaquetadas).
  - Resto de la cola (`0x53000–0x5a000`) = mayormente **ceros** (bss/padding) + 2 tablas pequeñas al final.
- **Las "islas EQ profundas"** (0x2cc00, 0x2d700, 0x39200) que parecían tablas compartidas son en realidad
  **regiones a ceros** compartidas (padding), no LUTs de librería. Se corrige esa lectura del hallazgo B.
- ❌ **No se hallaron arrays explícitos grandes de coeficientes FIR int16.** La cadena FM→CVBS del tercero
  parece implementada **sobre todo como código** (con constantes embebidas pequeñas + la LUT de `0x52000`),
  no como grandes tablas de coeficientes. 🟡 **Límite honesto:** sin desensamblador de la ISA (VLIW
  propietario) no se pueden separar coeficientes embebidos de instrucciones dentro del código NOP-padded,
  ni leer el demod/LUT de vídeo con certeza. No se pudo; se sugiere continuar con otro agente especialista
  si hiciera falta el desensamblado instrucción a instrucción (requiere SLEIGH/toolchain del DSP, inexistente público).

## Estado (final de este frente offline)
✅ Entregado. (1) Contenedor y mapa de regiones; (2) veredicto de ISA = **DSP VLIW propietario 16/32-bit**
(CEVA-XC = hipótesis externa no verificable); (3) caracterización de lo que el tercero añadió/reescribió.
Firmware DJI descifrado NO subido al repo (solo offsets/hashes/informe). El RE instrucción-a-instrucción
del demod queda bloqueado por falta de toolchain público para la ISA del DSP.

## Commits

| Hash | Asunto |
|---|---|
| `17b8878` | docs(dsp): estructura del contenedor y mapa de regiones |
| `0e0a213` | docs(dsp): veredicto de ISA (VLIW propietario 16/32-bit) |

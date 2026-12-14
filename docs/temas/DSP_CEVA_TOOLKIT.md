# Bitácora — Toolkit CEVA del investigador aplicado al DSP del Sparrow2

> Frente nuevo (2026-12-12, coordinador con Fable/Opus). Un investigador entregó
> `Sparrow2_CEVA.zip` (24 MB) con documentación CEVA, fotos de placas y, lo decisivo,
> **tablas de decodificación del ISA CEVA** (proyecto `seewa-eks` de fxsheep, brute-force
> vía TRACE32) y un wrapper de desensamblador NXP para CEVA **SPF2**. Objetivo: probar esas
> herramientas y **aplicarlas a nuestras imágenes del DSP descifradas** para, por fin,
> desensamblar el código (cae el muro "VLIW propietario sin desensamblador público" de
> [DSP_ISA_RE](DSP_ISA_RE.md) / [DSP_ISA_RE_OPUS](DSP_ISA_RE_OPUS.md)).

## Material (local, ignorado por git; NO se sube firmware DJI ni las tablas de terceros)
- Paquete extraído: `captures/sparrow2-ceva-tools-20261212/Sparrow2_CEVA/` (ignorado).
  - `01_Documentos/`: PDFs CEVA (ToolBox, TRACE32 CEVA-X, XC5/XC323, XC16, **X1622**, PentaG…).
  - `02_Placas/`: fotos de PCB (Avata2 S2, N3, O4) — para identificar el core físico.
  - `03_Codigo/seewa-eks/info/insn_decoding/`: **tablas de lookup máquina→desensamblado TRACE32**
    (`insn_16.txt` 65536 entradas, `insn_32_0x100.txt.xz` 4.194.304 entradas), README y visualizadores.
  - `03_Codigo/NXP_SPF2/`: `spf2-dis.c/.h`, `opcode/spf2.h` (binutils).
  - `03_Codigo/NuttX/arch/ceva/src/xc5/`, `03_Codigo/FishSemi/`: soporte toolchain CEVA XC5.
  - `04_Evidencias/`: CSVs de inventario/fuentes, `Verificar.py` (SHA256), `Caso_fxsheep.md`.
- DSP descifrados nuestros (de frentes previos): `captures/dsp-plain-{stock,alt}-predsp*/dsp_plain.bin`
  (stock 245760 B, tercero 368640 B), `captures/dsp-plain-oracle/<sha>/` (familia DJI).

## Hallazgos

### ✅ Hallazgo 1 (2026-12-12): la tabla de seewa-eks casa con NUESTRO firmware — `0x3CA0 = SQ.nop`
- `insn_16.txt`: enumeración completa 0x0000–0xFFFF del parcel de 16 bits → desensamblado TRACE32.
  Entradas con bit15=1 salen como `undef 0xXXXX0000` ⇒ son la mitad alta de una instrucción de 32 bits
  (instrucciones de 16 bits reales = 0x0000–0x7FFF, todas tabuladas).
- `insn_32_0x100.txt.xz`: espacio de 32 bits muestreado a granularidad de 256 (8 bits bajos = 0),
  índice `(word & 0x3FFFFFFF) >> 8`.
- Codificación (README seewa + ejemplos): parcel de 16 bits little-endian; **bit15=1 ⇒ instrucción de
  32 bits** (parcel alto primero en memoria: `word32 = (p0<<16)|p1`); **bit14=1 ⇒ combinación VLIW**
  (`||` con la siguiente, misma ejecución). NOP = `0x3ca0` (`SQ.nop`).
- **Correlación directa:** nuestro firmware tiene NOP = `0x3ca0` (bytes `a0 3c`), exactamente el `SQ.nop`
  de la tabla. Es el primer punto de anclaje entre el dataset de fxsheep y el DSP del Sparrow2. ✅
- ⚠️ Cautela del propio paquete (`LEEME.txt`): "el caso de fxsheep corresponde a **otro dispositivo**".
  El match de NOP es fuerte pero es 1 punto; la prueba real es decodificar el runtime stock de DJI y ver
  si sale **coherente** (ver hallazgo 3).

### 🟡 Hallazgo 2 (2026-12-12): el desensamblador NXP SPF2 NO es usable aquí (lib propietaria + otro core)
- `spf2-dis.c` es un wrapper binutils que hace `dlopen` de `cevaxasmsrv.dll` (propietaria de CEVA, **no
  incluida** en el paquete) y carga la DB `loadDb("xm8")` (CEVA-**XM**, no el XC/baseband nuestro).
  ⇒ Sin el toolbox CEVA de pago no desensambla, y además apunta a otro núcleo. Se descarta como vía directa;
  queda como referencia de que existe tooling binutils para CEVA.
- La vía accionable es **las tablas de seewa-eks** (lookup puro, sin dependencias propietarias).

### ✅✅ Hallazgo 3 (2026-12-12): CAE EL MURO — la tabla desensambla nuestro DSP (código DJI coherente)
Herramienta nueva: `framework/sdr/dsp_re/ceva_disasm.py` (lookup puro contra las tablas seewa-eks;
solo lectura). Aplicada al **runtime stock de DJI** descifrado (`dsp-plain-stock-predsp/dsp_plain.bin`):
- **Idioms DSP reales y coherentes** en el prefijo-runtime `0x500+`: cargas/almacenes `LS0/LS1.ld/st`,
  `SQ.call{t}`/`SQ.ret`, comparaciones `SC.cmps{eq/neq/lt}`, ALU `A.S/A.L.add/mov/and/or/clr`,
  `push/pushd/pop`, `SQ.dint`, `SQ.nop`, direccionamiento con auto-incremento `(r0)+#imm`.
- **Estructura de función visible:** en `0x50a` prólogo `LS0.pushd{2dw} r7,g0` … en `0x51e` epílogo
  `SQ.ret`; se repiten stubs equivalentes en `0x55a`/`0x594` (tabla de thunks). Eso **no** sale de
  desensamblar con la ISA equivocada.
- **Cobertura decodificable** (métrica débil porque la tabla de 16 bits cubre todo 0x0000–0x7FFF): código
  `0x500–0x7200` = 94.6% (nop 10.3%), código `0x1000–0x20000` = 87.6% (nop 7.9%).
- **Veredicto:** el ISA de seewa-eks (CEVA-X, brute-force TRACE32 de fxsheep) **aplica a nuestro DSP
  Sparrow2**. Confianza **ALTA** a nivel de **mnemónico** (ancla `0x3ca0=SQ.nop` + idioms + estructura).
  Límite honesto: el **detalle de operandos** de las instrucciones de 32 bits es **aproximado** — la tabla
  de 32 bits está muestreada a granularidad 0x100 (8 bits bajos = 0), así que inmediatos/offsets de salto y
  algún registro quedan sin precisión fina (se anota `; +low8=0xNN`). Para operandos exactos haría falta el
  desensamblador real (TRACE32 / toolbox CEVA). **Pero el flujo de instrucciones y los opcodes SÍ son legibles.**
- ⇒ Corrige la conclusión de [DSP_ISA_RE](DSP_ISA_RE.md)/[DSP_ISA_RE_OPUS](DSP_ISA_RE_OPUS.md) "sin
  desensamblador público": **sí lo hay** (tabla seewa-eks). El RE instrucción-a-instrucción del demod del
  tercero pasa de "no viable" a **viable a nivel de mnemónico**.

### ⚠️ Nota de framing (corrección aplicada el 2026-12-12)
El primer `ceva_disasm.py` usaba "bit15⇒32 bits", lo que destrozaba la alineación (tragaba NOPs de 16
bits como mitad baja de 32 bits, con `; +low8=0xa0` espurios). **Regla correcta y ya implementada:** se
consulta cada parcel de 16 bits en `insn_16`; **solo** si la entrada es `undef 0xVVVV0000` es la mitad
alta de una instrucción de 32 bits. El `|| ...` (VLIW) viene horneado en la propia entrada de 16 bits
(p.ej. `0xDC80 = SQ.dint || SC.cmps`). Verificado contra la tabla: `0x89E6=A.M0.add`, `0x9AA0=SQ.brr`,
`0xB391=LS1.ld`, etc. son instrucciones de 16 bits válidas (bit15 NO implica 32 bits).

### ✅ Hallazgo 4 (2026-12-12): el núcleo "misterioso" del tercero = código DSP de filtrado (FIR/correlación)
Desensamblado del núcleo propio del tercero (`dsp-plain-alt-predsp/dsp_plain.bin`, offsets `0x3bc40–0x46000`,
el "~19 KB NOP-pesado sin strings DJI" de [DSP_ISA_RE](DSP_ISA_RE.md) H14/16): 98.3% decodable, 55% NOP,
casi todo instrucciones de 16 bits. Filtrando NOP y el ruido de ceros (`0x0000→SC.cmps`), las operaciones
de procesamiento presentes son inequívocas:
- **MAC/multiplicación:** `A.M0/A.M1/B.M0.mac3` (multiply-accumulate), `A.M0.mpy`, `A.M0.mad` (mult-add),
  `A.M1.mpy{a}`. Secuencias de `mpy` consecutivas (0x3d85a…0x3d99e) = kernel multiplicativo desenrollado.
- **Bucles hardware:** `SQ.bkrep` (block-repeat del CEVA) repartidos por toda la región = bucles de filtro.
- **Escalado/acumuladores:** `A.S.shift`, `SC.shifts` (ar), `A.S.clr{rnd}` (limpiar acumuladores con redondeo).
- **Streaming:** `LS0/LS1.ld/st` con auto-incremento y `LS0.modr` (registros de módulo = buffers circulares).
- ⇒ Firma clásica de **filtrado FIR / correlación** (la base de un demod). Confirma, ahora a nivel de
  instrucción, lo que antes era inferencia: el tercero escribió una cadena de **DSP de señal**, no glue trivial.
- 🟡 **Límite honesto (precisión de operandos):** el valor de 16 bits por sí solo **no fija** inmediatos
  (p.ej. `bkrep #0x0,0x0`, contadores de bucle) ni todos los registros (`mpy a0h,a0h,a0` sale fijo). Para
  coeficientes, taps y recuento de taps exactos haría falta el desensamblador real (TRACE32/ToolBox CEVA) o
  RE de los campos de operando. **Reconstruir el algoritmo exacto no es fiable solo con esta tabla**; sí lo es
  **caracterizarlo** (qué clases de operación, estructura de bucles).

### ✅ Hallazgo 5 (2026-12-12): identificación del core — familia CEVA-X/XC (perfil X1622), por fin con respaldo propio
- El decoder de seewa-eks que **sí** desensambla nuestro firmware está configurado para **CEVA-X1622**
  (`Caso_fxsheep.md`, `Matriz.csv` B3/C1). La toolchain de FishSemi/Pinecone (Xiaomi) y NuttX compila el DSP
  con `-TARG:arch=cevaxc5` y el compilador `cevaxccc` (`Toolchain.defs`), RTL-version dependiente ⇒ núcleo
  **CEVA-X/XC**. Los mnemónicos observados (`A.S/A.L`, `M0/M1` MAC, `LS0/LS1`, `SQ`, `SC`, predicados
  `prs/prg/pra`, `bkrep`) son del ISA **CEVA-X2/XC**.
- **Evidencia nuestra > la del investigador.** Él solo tenía el match aislado `0x3CA0=SQ.nop` y declara
  honestamente "compatibilidad binaria con el S2 **no establecida**". Nosotros desensamblamos coherentemente
  **tanto el runtime stock de DJI** (estructura de función push/call/ret) **como el código del tercero**
  (idioms de filtrado) ⇒ la tabla X1622 es **binariamente compatible** con el DSP del S2 a nivel de
  mnemónico. Pasa de 🟡 hipótesis externa a **✅ verificado por desensamblado** (nivel mnemónico).

### ✅ Hallazgo 6 (2026-12-12): integridad del paquete + rumbo
- `04_Evidencias/Verificar.py` (sha256 contra `SHA256SUMS.txt`): **81 archivos, 0 incidencias** — paquete íntegro.
- **El rumbo del proyecto no cambia:** la vía productiva/publicable sigue siendo el **demod FM→CVBS en el
  Cortex-M7** (`framework/sdr/fm_*`), no reimplementar el DSP del tercero/DJI. Este desensamblado es
  **conocimiento de confirmación** (qué hace su DSP) y herramienta disponible, no un camino nuevo obligado.
  Útil si en el futuro se quiere contrastar la cadena del tercero contra nuestra implementación del M7.

## Cómo reproducir
```bash
# Desensamblar una región (tablas en la carpeta ignorada del paquete):
python -I framework/sdr/dsp_re/ceva_disasm.py \
  --bin captures/dsp-plain-stock-predsp/dsp_plain.bin --start 0x500 --len 0x80
# Estadísticas de cobertura:
python -I framework/sdr/dsp_re/ceva_disasm.py --bin <dsp.bin> --start <off> --len <n> --stats
# Tablas por defecto: captures/sparrow2-ceva-tools-20261212/.../seewa-eks/info/insn_decoding
```

### ✅ Hallazgo 7 (2026-12-12): 2º paquete (TRACE32/VSCode) — los VSIX son front-ends; el motor real es TRACE32 PowerView
Felipe entregó el paquete ampliado (`Sparrow2_CEVA_TRACE32.zip` + `Ceva_TRACE32_VSCode.zip`; extraído en
`captures/sparrow2-ceva-trace32-20261212/`, ignorado; integridad `Verificar.py` = 88 archivos, 0 incidencias).
- **Las tres extensiones VSIX NO desensamblan por sí solas** (inspección de `extension/package.json`):
  - `ceva.ceva-toolbox-studio-1.2.1`: IDE para procesadores CEVA; comando `ceva-studio.setSdkPath`
    ⇒ **requiere el SDK CEVA ToolBox instalado** (aparte, licenciado, **no incluido**).
  - `lauterbach.trace32-debug-0.1.0`: adaptador de depuración; `trace32.runScript` ⇒ **requiere TRACE32
    PowerView instalado**.
  - `lauterbach.practice-0.8.16`: solo soporte de lenguaje PRACTICE (`.cmm`).
- **Motor real de desensamblado operando-preciso + ISS (simulador) = TRACE32 PowerView** (desensamblador
  CEVA-X: `t32mceva`, `t32cevadislink`, `debugger_cevax`; en modo simulador desensambla/traza **sin
  hardware**). Es la herramienta de la que fxsheep sacó las tablas. ⇒ **Levantaría el límite de operandos**
  del hallazgo 4 y permitiría ejecutar/trazar el demod del tercero.
- **Descarga:** `06_Agente_PC/Descargar_TRACE32.txt` = tarea del agente del PC: bajar **un** paquete del
  portal oficial (`portal.lauterbach.com`, ref `R.2026.09.000196294`) con la **sesión autorizada de Felipe**,
  verificar la suma publicada, **listar sin instalar ni ejecutar**, informar componentes CEVA. Destino fuera
  del repo: `<CEVA_ROOT>\TRACE32\`. Opciones: `windows.7z` 2,15 GB o `complete.tar.xz` 3,17 GB.
  🟡 **Pendiente de confirmación de Felipe** (acción pesada + sesión autenticada).
- ⚠️ Nota del paquete: "la presencia de componentes CEVA no demuestra compatibilidad con Sparrow2" (aunque
  nuestro desensamblado por tabla, hallazgos 3–5, ya la respalda a nivel mnemónico). Rumbo sin cambio (demod M7).

### ✅ Hallazgo 8 (2026-12-12): TRACE32 PowerView descargado y verificado — trae el motor CEVA-X (incl. X1622)
Felipe bajó el paquete desde su cuenta Lauterbach (el navegador de automatización no guarda descargas y la URL
CDN da 403 sin su sesión; lo descargó él). **No instalado ni ejecutado** (solo listado), según la tarea.
- **Archivo:** `D:\Descargas\TRACE32_R_2026_09_000196294_windows.7z` (fuera del repo; `.7z` ignorado por `.gitignore`).
- **Tamaño:** 2.151.082.187 B (2,15 GB). **MD5 = `C689152FABC30A5103C2FF6B42FC7887` ⇒ COINCIDE** con la suma
  publicada del portal (descarga íntegra y auténtica). **SHA-256 local:**
  `6E26F7CD387B26554A594EDC0E36290154DE8155B2F730F300BE2085F1D82C8E`.
- **Contenido** (`7z l`, sin extraer; listado en `captures/.../t32_windows_7z_listing.txt`, ignorado):
  36.648 archivos / 4.985 carpetas, 15,25 GB sin comprimir. Versión `R.2026.09.000196294` (2026/09).
- **Componentes CEVA-X (ejecutables/librerías):**
  - `files\bin\windows64\t32mceva.exe` (31,3 MB) — instancia TRACE32 con **simulador + depurador CEVA**
    (también `windows\` x86 y `windowsarm64\`). Es el backend al que conecta la extensión `trace32-debug`.
  - `files\bin\windows64\t32cevadislink.dll` (273 KB) — **librería desensambladora CEVA** (motor operando-preciso).
- **Demos/soporte de core (incl. el nuestro):** `files\demo\cevax\hardware\{x1620,x1,x2,bx1,bx2,npn32,npn64}\`,
  `files\demo\cevax\etc\virtual_terminal\demo_x1622.a` + `startup_x1622.cmm` (y `xc323`), `files\percxc323.per`.
- **Manual:** `files\pdf\debugger_cevax.pdf` (708.340 B) — idéntico al `02_TRACE32_CEVA-X.pdf` del 1er paquete.
- **Licencia:** el portal marca "Required Maintenance: Sep 2026"; usar TRACE32 (incl. el ISS) **requiere
  licencia/mantenimiento válidos** de Felipe. No se ejecutó nada aquí.
- ⇒ **Con esto se puede desensamblar/simular el DSP a nivel operando-preciso** (levanta el límite del
  hallazgo 4): instalar TRACE32, cargar `dsp_plain.bin` en el ISS CEVA-X (perfil x1622/xc323) con un `.cmm`,
  y desensamblar/trazar la cadena del tercero. 🟡 Pendiente de que Felipe decida instalar y seguir.

## Commits
| Hash | Asunto |
|---|---|
| `79ceb79` | docs(dsp-ceva): toolkit CEVA — desensamblador por tabla seewa-eks rompe el muro del DSP |
| `8b7b51f` | docs(dsp-ceva): framing correcto + core del tercero = filtrado FIR/corr + ID CEVA-X1622 |
| `0ec60ae` | docs(dsp-ceva): 2º paquete TRACE32/VSCode — VSIX son front-ends; motor real = PowerView |
| (pendiente) | docs(dsp-ceva): TRACE32 PowerView descargado+verificado (MD5 OK); inventario motor CEVA-X |

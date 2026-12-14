# DSP_CEVA_AUTHORING — convenciones para escribir NUESTRO código de DSP (CEVA-X1622)

> Base para autoría del firmware de DSP propio (cadena **MRC + FM→CVBS**) que vamos a
> forjar y probar en las gafas. Convenciones **derivadas del desensamblado operando‑preciso
> real** (TRACE32 ISS + `ceva_disasm.py`), no inventadas. Lo que es inferencia de rol va
> marcado 🟡. **Clean‑room:** aprendemos el **ISA/plataforma** (de firmware stock DJI y del
> manual CEVA); **no** transcribimos el algoritmo del tercero — su kernel solo se caracteriza.
>
> Herramientas: [`../../framework/sdr/dsp_re/ceva_asm.py`](../../framework/sdr/dsp_re/ceva_asm.py)
> (ensambla 16 bits exacto), [`asm_oracle.py`](../../framework/sdr/dsp_re/asm_oracle.py)
> (TRACE32 ISS como **oráculo de disasm** para fijar encodings de 32/48 bits),
> [`resolve32.py`](../../framework/sdr/dsp_re/resolve32.py)
> (encode operando‑preciso de 32 bits: baraja la familia con el oráculo),
> [`mac_trace.py`](../../framework/sdr/dsp_re/mac_trace.py) (arné de ejecución en el
> ISS: descubre registros y verifica que el SIM **no** ejecuta — §8),
> [`forge_dsp_img.py`](../../framework/sdr/dsp_re/forge_dsp_img.py) (empaqueta) y
> [`verify_forge_pipeline.py`](../../framework/sdr/dsp_re/verify_forge_pipeline.py) (E2E).
> Ver `DSP_MOD_FUNDAMENTO.md`, `DSP_CEVA_TRACE32_SIM.md`.

## 1. Modelo de registros (de los mnemónicos observados)

| Clase | Ejemplos vistos | Rol (✅ observado / 🟡 inferido) |
|---|---|---|
| Acumuladores | `a0`,`a1`,`a3`,`a5`,`a10`,`a12` | ✅ destino de MAC/ALU (`A.M0.add a0,a10,a12`); 🟡 anchos de acumulador |
| Generales | `r0`…`r7`, `g0`,`g1`,`g7` | ✅ punteros/índices (`LS0.ld (r2)+#..`); `g*` 🟡 globales/base |
| Coef/dato | `c1`,`c2`,`d1` | ✅ operandos de carga ancha (`LS1.ld{dw,dup,u} (r3)+#..,c1,d1`) 🟡 bancos de coef |
| Módulo (circular) | `modu0`,`modu1`,`modu2`,`moda`,`modr` | ✅ registros de **buffer circular** (`LS0.modr (r1)+#0x10`) |
| Predicados | `prs0..prs3`,`pra0`,`prg` | ✅ ejecución condicional/VLIW (`SC.cmps{eq} r5,#0,prs1`) |
| Control | `imask` | ✅ máscara de interrupción (`SQ.set #0x10,imask`) |

Sufijos de half/word vistos: `r3h`/`g1l` (half alto/bajo), `{b}`/`{w}`/`{dw}` (byte/word/double).

## 2. Unidades funcionales (slots VLIW)

- **`A.` (ALU/MAC):** `A.S.*` escalar (`A.S.mov`,`A.S.add`,`A.S.shift`,`A.S.clr{rnd}`),
  `A.M0.*`/`A.M1.*` **MAC** (`mac3`,`mpy`,`mad`,`add{cf}`,`cmp`). Es el motor de señal.
- **`LS0.`/`LS1.` (load/store):** `ld`/`st` con **post‑incremento** `(rN)+#imm`, `push/pop`,
  y **direccionamiento circular** vía `modr`/`modu` (buffers en anillo).
- **`SQ.` (secuenciador):** `call{t}`,`ret`,`brr{t}` (salto relativo), `bkrep` (**bucle
  hardware** block‑repeat), `nop`=`0x3ca0`, `dint`, `set …,imask`.
- **`SC.` (escalar/compare):** `cmps{eq/neq/lt}`, `mov`, `shifts`.
- **VLIW:** dos ops en paralelo con `||` (p.ej. `SQ.ret || SC.cmps{eq} r4,#0x6,prs0`). El
  ensamblador 16‑bit casa la cadena **exacta** incluido el `||`.

## 3. Modos de direccionamiento y bucles (lo que usaremos)

- **Lectura del anillo IQ:** el RXDFE deja `[A_I,A_Q,B_I,B_Q]` (int16) en SHARERAM. Se leen
  con `LS0/LS1.ld{...} (rN)+#imm` (post‑inc) y, para tratarlo como anillo, con `modr`/`modu`.
- **MAC desenrollado / bucle:** kernel multiplicativo con `A.M0/M1.mpy|mac3` dentro de un
  `SQ.bkrep` (contador de bucle); acumuladores limpiados con `A.S.clr{rnd}` y escalados con
  `A.S.shift`/`SC.shifts`.
- **Salida:** escribir el resultado (banda base/luma) a un buffer de salida con `LS*.st`,
  de donde el camino de vídeo lo recoge por IPC (`DA_AP_2_DSP`).

## 4. Flujo de autoría (toolchain, verificado)

1. **Escribir** `*.cevasm` (una instrucción por línea; `;` comentario; `#` = inmediato).
2. **16 bits:** `ceva_asm.py asm` los ensambla exacto (36.229 mnemónicos round‑trip).
3. **32/48 bits (MAC/filtro):** **no hay ensamblador** CEVA (ni SDK en disco, ni
   `Data.Assemble` útil — es inerte, §7). Se fijan con `resolve32.py` sobre el **oráculo**:
   la tabla seewa‑eks da los bits altos (familia `idx`) y `sweep_family(idx)` baraja los
   512 candidatos `bit30×low8` en el ISS, devolviendo el mapa texto→word exacto; se lee el
   word del operando deseado. Mientras una op no esté fijada, va como `.word 0x…` crudo.
4. **Injertar + forjar:** `forge_dsp_img.py` (overlay en el plaintext stock + re‑empaqueta IM*H).
5. **Verificar E2E offline:** `verify_forge_pipeline.py` (asm→forja→descifrado→disasm coherente).
6. **Cargar en gafas** por el bypass #2 (`ALT_MODEM_BRINGUP.md`) — paso con gate.

## 5. Diseño de la rutina MRC (nuestra, de primeros principios)

**Objetivo:** combinar las 2 cadenas (diversidad) maximizando SNR antes del demod FM.
**MRC coherente** por muestra: `y = wA·A + wB·B`, con pesos ∝ conjugado/energía
(`wX ∝ X*·|X|⁻²` → en la práctica, combinación ponderada por `|A|²`,`|B|²`). Mapeo a CEVA:

```
; por bloque de N muestras (bkrep N):
;   cargar A_I,A_Q,B_I,B_Q del anillo (LS0/LS1.ld post-inc)
;   |A|^2 = A_I*A_I + A_Q*A_Q         (A.M0.mac3 -> a_ea)
;   |B|^2 = B_I*B_I + B_Q*B_Q         (A.M1.mac3 -> a_eb)
;   y_I = A_I*|A|^2 + B_I*|B|^2        (MAC ponderado)
;   y_Q = A_Q*|A|^2 + B_Q*|B|^2
;   escalar (A.S.shift) y almacenar y_I,y_Q (LS*.st) al buffer de salida
```

🟡 **Pendiente de precisión:** los anchos de acumulador, el formato Q (punto fijo) y el
escalado exacto se fijan con TRACE32 (traza del kernel stock) antes de dar la rutina por
correcta. El esqueleto vive en `framework/sdr/dsp_re/cevasm/mrc_step.cevasm`.

### 5.1 Modelo de operandos MAC (✅ verificado por oráculo **y ejecutado en el SIM**, 2026-12-13)

**CORREGIDO** tras la 2ª revisión de Felipe (`Prueba_MAC3_X1622`) y verificación propia
en el ISS. El **mapa de campos** de `A.M0.mpy/mac3/mad` es:

| Campo | Bits de la palabra de 32 b | Sintaxis | Valor |
|---|---|---|---|
| `f1` (factor 1)        | `[3:0]`  | `aXh` (mitad alta, 16 b con signo) | `a0h`…`a15h` |
| `f2` (factor 2)        | `[7:4]`  | `aXh` | `a0h`…`a15h` |
| `dst`/acum (**3er operando**) | `[11:8]` | `aX` (acumulador completo) | `a0`…`a13` |
| `selector` de predicado | `[24:22]` | sufijo `?prXX` | ver abajo |

**Corrección importante:** el **destino es el 3.er operando** (bits `[11:8]`), no el
primero. Verificado por EJECUCIÓN en el SIM (§8): `A.M0.mpy a0h,a1h,a2` con `a0h=3,a1h=5`
deja **A2=15** (`=3·5`). Fórmula: `word = base | (dst<<8) | (f2<<4) | f1`.

**Predicado (CORRIGE la nota previa de que `?pra0`=«siempre»):** el selector vive en
bits `[24:22]` (8 valores). `0..6 = ?pra0,?pra1,?pra2,?pra3,?prg0,?prg1,?prg2`; **`7` =
sin sufijo = INCONDICIONAL**. Verificado por oráculo: `0x88000200`→`…,?pra0` (sel 0),
`0x89C00200`→`…` sin sufijo (sel 7). ⇒ `?pra0` es un **predicado real (condicional)**, NO
«siempre». Para ejecución incondicional hay que usar **selector 7** (`| 0x1C00000`):
bases incondicionales **`A.M0.mpy` = `0x89D80000`**, **`A.M0.mac3` = `0x89C00000`**,
`A.M0.mad` = `0x89C60000`. `A.M1.*` es el 2.º slot MAC.

**Aritmética (✅ ejecutada en el SIM, §8):**
- **Signo:** multiplicación **con signo** (`0xFFFF`→`1`, `0x8000`²→`0x40000000`).
- **Formato Q:** producto **crudo, sin doblar** (`0x4000`²→`0x10000000`, no `0x20000000`)
  ⇒ convención tipo **Q30/entero**, **no Q31**. El factor es la mitad alta `aXh` (16 b);
  el producto 16×16 cae en los 32 b bajos del acumulador de 40 b.
- **`mpy` sobrescribe** el destino (no acumula); **`A.S.add x,y,x`** suma acumuladores
  (`x=x+y`, 16 b, `word=0x1000|(y<<4)|x`) — también ejecuta en el SIM.

### 5.2 Núcleo aritmético del kernel MRC — ✅ escrito y **VALIDADO EN EL SIM** (2026-12-13)

El cuerpo de `cevasm/mrc_step.cevasm` contiene la **red real** del combinador MRC con
**`mpy` + `A.S.add`** (ambas EJECUTAN en el ISS; `mac3`/`mad` salen inertes en el SIM, §8,
así que no se usan — `mpy`+`add` es equivalente y además validable offline). Acumuladores:
`a1h..a4h = A_I,A_Q,B_I,B_Q`; `a9` temporal; `a5=|A|²`, `a6=|B|²`; `a7=y_I`, `a8=y_Q`.

| word | op | efecto |
|---|---|---|
| `89D80511` | `A.M0.mpy a1h,a1h,a5` | `a5 = A_I·A_I` |
| `89D80922` | `A.M0.mpy a2h,a2h,a9` | `a9 = A_Q·A_Q` |
| `1095` | `A.S.add a5,a9,a5` | `a5 = \|A\|²` |
| `89D80633` | `A.M0.mpy a3h,a3h,a6` | `a6 = B_I·B_I` |
| `89D80944` | `A.M0.mpy a4h,a4h,a9` | `a9 = B_Q·B_Q` |
| `1096` | `A.S.add a6,a9,a6` | `a6 = \|B\|²` |
| `89D80751` | `A.M0.mpy a1h,a5h,a7` | `a7 = A_I·\|A\|²h` |
| `89D80963` | `A.M0.mpy a3h,a6h,a9` | `a9 = B_I·\|B\|²h` |
| `1097` | `A.S.add a7,a9,a7` | `a7 = y_I` |
| `89D80852` | `A.M0.mpy a2h,a5h,a8` | `a8 = A_Q·\|A\|²h` |
| `89D80964` | `A.M0.mpy a4h,a6h,a9` | `a9 = B_Q·\|B\|²h` |
| `1098` | `A.S.add a8,a9,a8` | `a8 = y_Q` |

**Validado numéricamente en el ISS** (fuente → `ceva_asm` → 40 B → `Step`×12 en el SIM):
con `A_I,A_Q,B_I,B_Q = 0x2000,0x1000,0x0800,0x4000` (mitad alta) se obtiene
`|A|²=0x05000000`, `|B|²=0x10400000`, `y_I=0x01220000`, `y_Q=0x04600000`, **idénticos al
cálculo a mano**. No es solo encoding: la aritmética del kernel está comprobada offline.
Sigue válida la forja E2E sobre el `dsp.img` stock real (byte‑coherente, `total` intacto).

🟡 **Lo que NO se emite todavía (contrato de inyección + HW, no encoding ni aritmética):**
el *staging* del anillo IQ→acumuladores (vía registros generales, que el SIM **no**
confirma), el `SQ.bkrep` del bucle, y el *store* con escala Q. Requieren el contrato de
enganche (qué registros traen los punteros) y la **calibración del Q de salida** en HW.

## 6. Clean‑room / originalidad
- Idioms e ISA: del **manual CEVA** y del **runtime stock DJI** (plataforma). El kernel del
  tercero solo se **caracteriza** (qué clases de op), no se copia instrucción a instrucción.
- La rutina MRC se deriva de la **teoría de diversidad**, no de su binario. Ver `DSP_MOD_FUNDAMENTO.md` §5.

## 7. Encode de 32/48 bits: oráculo de disasm (✅ 2026-12-13)

**El puerto CEVA de TRACE32 trae desensamblador, no ensamblador.** Comprobado en el ISS:
`Data.Assemble P:x "SQ.nop"` **no escribe nada** en memoria (ni da error); la memoria sigue
en `0x0000`. No hay SDK/ensamblador de CEVA en disco (solo TRACE32). Por tanto `Data.Assemble`
**no** sirve para obtener encodings — hay que usar el desensamblador como **oráculo**.

**Modelo de bytes (fijado con `Data.Set` + `Data.List`):** el ISS almacena un `%Word` en
little‑endian pero hace **fetch big‑endian**. Para que decodifique el valor de instrucción
`V`, la memoria debe contener los **bytes big‑endian** de `V` (= lo que produce `swap16.py`
sobre nuestra imagen LE nativa). Ejemplos verificados:

| Memoria (bytes) | Fetch ISS | Disasm |
|---|---|---|
| `3c a0` | `0x3CA0` | `SQ.nop` |
| `0f 33` | `0x0F33` | `SC.mov a3,r3` |
| `a0 3c 33 0f` | `0xA03C330F` | `undef 0xA03C330F` (32 bits combinado) |

Una instrucción de 32 bits son **dos parcels `[alto, bajo]`**; el valor reportado es
`(parcel0<<16)|parcel1` (convenio seewa‑eks *"undef 0xVVVV0000"* = mitad alta). 48 bits = 3
parcels. Los **targets de `SQ.call` son absolutos** (`0x400` sale igual cargado en `0x1000`).

**Herramienta:** [`asm_oracle.py`](../../framework/sdr/dsp_re/asm_oracle.py) reutiliza
`trace32/disasm_dsp.cmm` + `swap16`; `disasm_parcels([...])` devuelve `(addr, code, mnemónico)`.
`--selftest` valida contra **firmware real** (stock `za530_pro`, offset `0x500`):

```
16b LS0.modr (real)  5C10          -> LS0.modr (r1)+#0x0
32b LS1.pop  (real)  B3EC49E6      -> LS1.pop{dw} modu2,?prs3
48b SQ.call  (real)  DB610000000D  -> SQ.call{t} 0x400,?pra0 || SC.cmps{eq} r5,#0x0,prs1
48b SQ.ret   (real)  3D083C1F0304  -> SQ.ret || SC.cmps{eq} r4,#0x6,prs0
```

**Encode de 32 bits operando‑preciso (✅ motor):** [`resolve32.py`](../../framework/sdr/dsp_re/resolve32.py).
`sweep_family(idx)` baraja los 512 words de una familia (`bit30∈{0,1}`×`low8∈0..255`, `bit31=1`,
`bits[29:8]=idx`) en **una** corrida del oráculo (binario de slots de 8 B que re‑sincroniza) y
devuelve el mapa `texto↔word` que decodifica TRACE32. Confirmado que `[31:30]` y `[7:0]` **sí**
codifican operandos (p.ej. `low8` cambia `{b}`↔`{dw}`, `modu2h`↔`modu2`, `r0`↔`r2`), así que el
disasm base de la tabla no basta. `--selftest` hace **round‑trip sobre firmware real**: barre la
familia de `0xB3EC49E6` y `0x873A0E20` y recupera un word cuyo disasm == el del oráculo (exacto
para `873A0E20`; equivalente válido para `B3EC49E6`).

🟡 **Siguiente:**
1. *Front‑end texto→idx* (mapear un mnemónico objetivo a su familia sin pista): necesita la tabla
   completa no muestreada o un modelo de qué bits son operandos. Hoy la familia se da por `--idx`
   o se localiza con `find_families_regex()`/`exact_idx()`.
2. *Núcleo MAC del kernel MRC*: **HECHO y validado en el SIM** — `cevasm/mrc_step.cevasm` lleva la
   red `mpy`+`A.S.add` real (§5.2), con encoding (§5.1), signo y formato Q **confirmados por
   ejecución** (§8). Queda la **trama I/O** (staging/bucle/store) y la **calibración del Q de
   salida**, que dependen del contrato de inyección y de hardware.

## 8. Ejecución en el ISS: SÍ ejecuta `mpy`+ALU (✅ CORREGIDO 2026-12-13, 2ª revisión de Felipe)

Se construyó un arné de ejecución ([`mac_trace.py`](../../framework/sdr/dsp_re/mac_trace.py):
`.cmm` que arranca el ISS, `Register.Set`, `Step`, vuelca registros).

**✅ Modelo de registros (ventana `Register` del ISS):** acumuladores `A0..A15` de
**40 bits** (`GG.HHHH.LLLL` = 8 guarda + 32); generales `R0..R7`/`G0..G7` (32 b); circulares
`MODU0..3`/`MODA`/`MOD0..2`; bucle `LC`,`LCI0..3`,`LCSTEP0..3`,`BKNEST0..1`; `PC`,`SP`,`RETREG*`.

**✅ El SIM SÍ ejecuta aritmética** (corrige el `❌ no ejecuta` anterior, que era un **fallo
de diseño de prueba**). Verificado con `Register.Set`+`Step`+relectura de acumuladores:
- `A.M0.mpy a0h,a0h,a2` con `A0=0x40000000` → **A2=0x10000000** (`=0x4000²`). Ejecuta,
  con signo, producto crudo (§5.1). `A.S.add a0,#1,a0` con `A0=0x100`→`0x101`; `A.S.add
  a5,a9,a5` suma acumuladores. **El kernel MRC completo (12 ops) reproduce el cálculo a
  mano en el SIM** (§5.2).
- **Lo que el SIM NO confirma:** (a) escrituras a **registros generales** (`SC.mov #5,r1`
  deja `R1=0`); (b) la **ruta de acumulación** `mac3`/`mad` (salen **inertes**: el 3.er
  operando no cambia, ni con latencia ni con el predicado fijado por un `cmp` previo).
- **Por qué la conclusión previa fue errónea:** el test usaba `SC.mov r1,r0` (GPR, no
  confirmado) y un `mac3` con A2 en la mitad equivocada (**factor 0**) + `mac3` inerte.
  Los tres se combinaron en el falso «no ejecuta». La 2ª revisión de Felipe
  (`Prueba_MAC3_X1622`) y la verificación propia lo refutan.

**Consecuencia (actualizada):** la **aritmética del multiplicador** (signo, formato Q,
producto) **SÍ** se valida en el SIM, y por eso el kernel usa `mpy`+`A.S.add` (ambos
ejecutan) en vez de `mac3`. Lo que el SIM no cubre —staging por GPR, store, y el `mac3`
real del chip— queda para **caracterización en hardware** (gafas, con gate).
`mac_trace.py` es el arné reutilizable. **Aviso de uso:** `cmd_exec` empaqueta el argumento
con `word32_to_parcels`, que para una instrucción de 16 b antepone un parcel `0x0000`
espurio; para 16 b, pasar el valor como lead (p. ej. `0xVVVV3CA0`) o construir los parcels
a mano (señalado por la 2ª revisión de Felipe).

**Sobre `Data.Assemble` (manual `02_TRACE32_CEVA-X.pdf`):** el soporte CEVA de TRACE32 se
apoya en **librerías externas del CEVA ToolBox** — `libcevaxasmsrv` (**ensamblador**) y
`lib<cpu>db` (desensamblador). No tenemos el ToolBox, lo que explica que `Data.Assemble`
sea inerte (falta `libcevaxasmsrv`) — por eso encodeamos por el **oráculo** de disasm. **La
simulación SÍ ejecuta** el multiplicador y la ALU (arriba); lo que falta del ToolBox es el
ensamblador, no el datapath. (Los PDFs de `01_Documentos` son *product notes*, sin
aritmética de instrucciones; por eso la semántica se fijó por EJECUCIÓN en el SIM.)

**Estado de la semántica numérica:** (a) **signo y formato Q del `mpy`** ✅ **CONFIRMADOS en
el SIM** (§5.1); (b) el **`mac3` real del chip** (acumulación con saturación/modo) sigue
🟡 — el SIM no lo modela; se usa `mpy`+`add` en su lugar y, si hiciera falta `mac3` nativo,
se caracterizaría en hardware; (c) el **escalado Q de salida** y el *staging* se calibran en
HW. El **encoding** y el **modelo de registros** ya estaban cerrados.

### 8.1 Regla de longitud de instrucción (✅ verificado por oráculo 2026-12-13)

Al escribir el kernel surgió la ambigüedad de longitud (16/32/48 b) que causa la
desincronización del Hallazgo 4. Probado con el oráculo (parcel aislado + nops, se mide
cuántos parcels consume), la **longitud del lead la fijan los 2 bits altos del primer
parcel**:

| bits [15:14] del lead | rango | longitud del lead |
|---|---|---|
| `0x` (bit15=0) | `0x0000–0x7FFF` | **16 bits** (1 parcel) |
| `10` (bit15=1,bit14=0) | `0x8000–0xBFFF` | **32 bits** (2 parcels) |
| `11` (bit15=1,bit14=1) | `0xC000–0xFFFF` | **32 b + slot VLIW paralelo** (`||`, ≥48 b) |

Ejemplos verificados: `0x3CA0`→16 b; `0x8800 0x3CA0`→`88003CA0 A.M0.mac3{uu}…` (32 b,
el 2º parcel son operandos); `0xC800 …`→`A.M0.mac3 … || SQ.nop` (32 b + paralelo). El
encadenado `||` dentro de un bundle añade parcels según el/los op(s) paralelos (regla de
"continuación" aún no aislada por completo).

**Consecuencia para el tooling:** `ceva_disasm.py` solo marca lead de 32 b cuando la
entrada de 16 b es `undef 0xVVVV0000`; **no** cubre las familias MAC/LS `0x8xxx–0xBxxx`
(cuya entrada de 16 b en la tabla es un mnemónico), así que **las decodifica como 16 b y
desincroniza** justo en las zonas MAC‑densas (por eso la región de señal del stock salía
como basura lineal). El **oráculo TRACE32 aplica la regla correcta**; sigue siendo la
fuente de verdad. Mejorar `ceva_disasm` con la regla bit15 (+ manejo del bundle `||`)
haría legibles las rutinas MAC del stock sin TRACE32 — pendiente (habilita §9).

## 9. Caracterización del DSP stock DJI (vía elegida, punto de entrada — 2026-12-13)

Felipe eligió fijar la **semántica numérica** caracterizando el **DSP stock DJI** (no el
ToolBox ni esperar a hardware). Clean-room: se caracteriza el stock DJI (plataforma); el
kernel del tercero NO se transcribe.

**Objetivo (imagen canónica):** `captures/dsp-plain-stock-predsp/dsp_plain.bin` (0x3C000 B,
plaintext, gitignored). El del tercero `captures/dsp-plain-alt-predsp/dsp_plain.bin` queda
**fuera** (solo se contrasta, no se copia). Nombres confirmados en `xor_recon.py`.

**Recon previa sobre la que construir:** `DSP_CEVA_PSEUDOCODE.md` + `captures/dsp-ceva-work/`
(`core.lst` 0x3bc40, `body7300.lst` 0x7300, `graft4ac40.lst` 0x4ac40); desensamblador
`ceva_disasm.py`.

**Preguntas a responder (de idioms de código que ya funciona en este chip):**
1. **Staging IQ→acumulador:** qué `LS*.ld` escribe acumuladores y en qué mitad/formato.
2. **Formato Q / escalado:** amplitudes de `A.S.shift`/`SC.shifts` alrededor de los `mac3`
   (revelan el punto fijo), y uso de `A.S.clr{rnd}`.
3. **Predicado:** valor de predicado en código incondicional (hipótesis fuerte: `?pra0` es
   el predicado "siempre/true" — el no-commit del ISS lo causó el SIM, no la predicación;
   lo confirmó que `SC.mov r1,r0`, sin predicado, tampoco commiteó).
4. **Estructura de bucle:** `SQ.bkrep` + punteros de anillo (`modr`/`modu`) en la rutina de señal.

**Método:** localizar la(s) rutina(s) MAC-densas del stock (clúster de `A.M0/M1.mac3/mpy`),
leer el patrón clear→load→MAC→shift→store, y derivar las convenciones. Resultado → §5
(diseño MRC) con el formato Q/escala fijados y marcados ✅.

## 10. Paquete de investigación de Felipe + verificación (2026-12-13)

Felipe aportó `Ceva_Sparrow2_Investigacion_y_Ensamblador.zip` (extraído a
`captures/incoming/ceva_sparrow2_zip/`, gitignored; **no** se commitea). Contenido útil y
lo **verificado** (regla de Felipe "igual verifica"):

- **`X1622/asm16.py`** — ensamblador de 16 bits **por campos de bits** (hipótesis del perfil
  X1622 de fxsheep) para el subconjunto ALU/escalar (SC.*, A.S.*, A.L.*); **no** cubre MAC,
  VLIW, memoria ni instrucciones largas. Nuestro `ceva_asm.py` (por tabla) sigue siendo más
  autoritativo para 16 bits; el valor de `asm16.py` es el **modelo de campos**.
- **Idioms validados contra el oráculo TRACE32** (su `ejemplo.asm`→`ejemplo_listado.txt`):
  `0x1800`→`A.S.mov r0,a0` (staging general→acum, §5.1 ✅); `0x1AF0`→`A.S.shift{dw,ar}
  a0,#0xFFFFFFFF,a0` (escalado ✅); `0x1310`→`A.S.add a0,#0x1,a0`; más `SC.mov`/`SC.adds`.
  Coinciden exactamente → confirma nuestro modelo de bytes y los idioms de pegamento del MAC.
- **✅ Verificado — el VSIX `ceva.ceva-toolbox-studio-1.2.1` NO trae toolchain:** 0 binarios
  nativos (`.exe/.dll/.so/.node/.wasm`); es una extensión VS Code pura JS/UI (webview de
  disassembly). Requiere el CEVA ToolBox instalado aparte → **no** desbloquea ensamblador ni
  simulador por sí solo. (La vía de semántica sigue siendo §9: caracterizar el DSP stock.)
- Los PDFs/tablas del zip son los mismos que ya teníamos en `captures/` (mismos SHA de
  `01_Documentos`, `seewa-eks`).

## 11. 2ª revisión de Felipe (`Prueba_MAC3_X1622`) — auditoría y resultados (2026-12-13)

Felipe aportó `Prueba_MAC3_X1622.zip` (extraído a `captures/incoming/prueba_mac3_zip/`,
gitignored). Incluye un CSV de las 1.536 entradas `A.M0/M1.mac3` (192 grupos × 8 selectores),
`hipotesis.json` (modelo aritmético), y `prueba_mac3.py` (12 casos sintéticos para el ISS).
**Auditados** los scripts antes de ejecutar (Python puro, solo SIM + datos sintéticos, un
fichero de salida nuevo; `prueba_mac3.py` construye los parcels con la instrucción como
*lead* → evita el bug de `cmd_exec`). Ejecutado en el SIM y **verificado independientemente**
con el oráculo y arneses propios. Regla «igual verifica» aplicada: nada se dio por bueno sin
reproducirlo.

**✅ Confirmado (por mi propia ejecución/oráculo):**
- **El SIM ejecuta `mpy` y la ALU escalar** (`A.S.add`). El kernel MRC completo reproduce el
  cálculo a mano (§5.2, §8).
- **`?pra0` NO es «siempre»**: el selector está en bits `[24:22]`; `?pra0`=sel 0 (condicional),
  **sel 7 = sin sufijo = incondicional** (§5.1). Mi conclusión previa queda **REFUTADA**.
- **Destino = 3.er operando** de `mpy/mac3`; factores = 1.º/2.º (§5.1). Mi mapa previo estaba
  invertido → **CORREGIDO**.
- **`mpy` con signo, producto crudo (Q30, sin doblar)** (§5.1/§8).
- Bug de `mac_trace.cmd_exec` con instrucciones de 16 b (parcel `0x0000` espurio) — **real**,
  anotado en §8.

**❌ Refutado:** el «el SIM no ejecuta» de §8 (era fallo de diseño de prueba: GPR + factor 0 +
`mac3` inerte).

**🟡 Pendiente:** el `mac3`/`mad` **nativo** (acumulación) no lo modela el SIM → se evita usando
`mpy`+`add`; el **escalado Q de salida**, el *staging* por GPR y el contrato de inyección se
calibran en **hardware**. La semántica exacta de `mac3` del chip (saturación/modo), si se
necesitara, también es de HW.

> Nota: la vía §9 (caracterizar el stock) ya **no** es la ruta crítica para la aritmética —
> el SIM la valida. §9 sigue siendo útil para el *contrato de inyección* (dónde engancha la
> rutina y qué registros traen los punteros), que sí requiere leer el stock o el hardware.

## 12. Veredicto formal de `asm16.py` (2026-12-14)

Felipe pidió verificar si el mini-ensamblador `asm16.py` **sirve**. Verificado con
`captures/scratch/asm16_verify.py` (gitignored): se ensambla cada instrucción con `asm16`,
se decodifica el word resultante con el **oráculo TRACE32** y se comparan.

**✅ Confirmado — SÍ sirve (para su subconjunto).** Normalizando el inmediato a entero con
signo de 32 b (asm16 lo imprime en decimal, `#-8`; el oráculo en hex, `#0xFFFFFFF8` — **mismo
valor, mismo word**):
- **Glue (las ops que necesitamos): 11/11** — `A.S.mov r,a`, `A.S.copy`, `A.S.add`, `A.S.neg`,
  `A.S.shift{dw,ar}` (escala), `SC.mov`. Todos los words coinciden con el oráculo.
- **Muestra aleatoria: 50/50.** Cero discrepancias de encoding.

La única diferencia es **cosmética** (decimal vs hex del inmediato); el encoding de `asm16` es
correcto en todos los casos observados de su subconjunto escalar/ALU.

**Alcance / uso:** `asm16.py` es un **generador cómodo del pegamento escalar** (staging
`A.S.mov`, escala `A.S.shift`, copias, sumas). **No** cubre MAC, VLIW, memoria ni instrucciones
largas → para esas seguimos con `ceva_asm.py` (por tabla) + oráculo. Política: usarlo para las
ALU/escalar y **verificar siempre contra el oráculo** antes de forjar.

## Commits

| Hash | Asunto |
|---|---|
| 6de6925 | feat(dsp): convenciones de autoría CEVA + esqueleto MRC |
| bf0f357 | feat(dsp): oráculo TRACE32 de disasm 32/48 bits (asm_oracle.py) + §7 |
| d22b597 | feat(dsp): resolve32.py — encode operando‑preciso de 32 bits (sweep_family) |
| 09f708b | docs(dsp-ceva): modelo de operandos MAC verificado por oráculo (§5.1) |
| a438dd9 | feat(dsp): mac_trace.py (arné ejecución ISS) + hallazgo "SIM no ejecuta" (§8) |
| a85be4f | docs(dsp-ceva): causa raíz — TRACE32 CEVA depende de libs del ToolBox (§8) |
| d93e82c | docs(dsp-ceva): staging/escalado MAC resueltos + paquete Felipe (§9–10) |
| dd41c1f | feat(dsp): núcleo aritmético MRC real verificado + predicado + regla de longitud (§5.2, §8.1) |
| 9ef1298 | fix(dsp): el SIM SÍ ejecuta — kernel MRC validado en el ISS + correcciones (predicado, campos, Q) (2ª revisión Felipe) |
| 65af7bc | docs(dsp-ceva): veredicto asm16.py — sirve para el pegamento escalar (11/11 + 50/50 vs oráculo) (§12) |

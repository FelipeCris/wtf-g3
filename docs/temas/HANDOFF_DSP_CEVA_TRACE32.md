# HANDOFF — DSP Sparrow2 / toolkit CEVA + TRACE32

**Frente:** lectura del DSP (CEVA-X/XC, perfil X1622) del módem Sparrow2 de las Goggles 3.
**Estado:** desensamblado por tabla funcionando; motor operando-preciso (TRACE32) descargado y verificado, **sin instalar**.
**Para:** agente de relevo (continuación). Este documento es estado + pendiente.
**Repo:** `<REPO_ROOT>` (rama `main`). Bitácora viva del frente: `docs/temas/DSP_CEVA_TOOLKIT.md`.

---

## 1. Qué está hecho y confirmado (✅)

- **El muro "DSP ilegible" cayó.** Hay un desensamblador por tabla que lee nuestro firmware a nivel de mnemónico.
  - Ancla dura: `0x3CA0 = SQ.nop` casa byte a byte con nuestro firmware (`a0 3c` LE) y con la tabla del investigador.
  - Core identificado con respaldo propio: **CEVA-X/XC, perfil X1622** (toolchain `cevaxc5`/`cevaxccc`, FishSemi/Pinecone).
- **Runtime stock DJI** desensambla coherente (prólogo `pushd`/`SQ.call`/`SQ.ret`, cargas/ALU reales) desde `0x500`.
- **Núcleo propio del tercero** (`0x3bc40`–`0x46000`, el "~19 KB que nadie pudo leer") = **filtrado DSP**: `mac3`/`mpy`/`mad` + `bkrep` (bucles hardware) + `clr`/`shift` + `ld/st` con `modr` → firma de **FIR/correlación** (base de un demod).
- **TRACE32 PowerView** descargado por Felipe e **íntegro** (MD5 coincide con el portal), inventariado sin instalar; trae el motor CEVA-X completo.

## 2. Límite honesto (🟡)

La tabla da **opcodes fiables pero NO operandos exactos**: inmediatos, contadores de bucle, registros y **coeficientes** salen degenerados (`mpy a0h,a0h,a0`, `bkrep #0x0,0x0`) por el muestreo `0x100` de la tabla de 32 bits y por venir de otro device. Reconstruir el **algoritmo exacto** (taps/coeficientes) exige el **simulador/desensamblador de TRACE32** (operando-preciso) — ya descargado, falta instalar y montar sesión.

## 3. Rutas locales (PC de Felipe, Windows)

### Firmware descifrado del DSP (entrada del análisis)
- Stock DJI:  `<REPO_ROOT>\captures\dsp-plain-stock-predsp\dsp_plain.bin`  (245.760 B)
- Tercero (DSP reemplazado): `<REPO_ROOT>\captures\dsp-plain-alt-predsp\dsp_plain.bin`  (368.640 B)
  - Región del núcleo propio del tercero: **`0x3bc40`–`0x46000`**.

### Desensamblador por tabla (nuestro)
- `<REPO_ROOT>\framework\sdr\dsp_re\ceva_disasm.py`
- Uso (con Python aislado `-I`, las tablas son datos de terceros):
  ```
  python -I framework/sdr/dsp_re/ceva_disasm.py --bin <dsp_plain.bin> --start 0x500 --len 0x140
  python -I framework/sdr/dsp_re/ceva_disasm.py --bin captures/dsp-plain-alt-predsp/dsp_plain.bin --start 0x3bc40 --len 0xa3c0 --stats
  ```
- Framing correcto: cada parcel de 16 bits se busca primero en `insn_16`; solo es instrucción de 32 bits si la entrada es `undef 0xVVVV0000`. El `||` VLIW viene horneado en la tabla de 16 bits.

### Tablas de decodificación seewa-eks (paquete 1 del investigador, extraído en zona ignorada)
- 16 bits (completo): `<REPO_ROOT>\captures\sparrow2-ceva-tools-20261212\Sparrow2_CEVA\03_Codigo\seewa-eks\info\insn_decoding\insn_16.txt`  (2.420.754 B)
- 32 bits (muestreado `&0xFF==0`): `...\insn_decoding\insn_32_0x100.txt.xz`  (3.394.692 B)
- Raíz del paquete 1: `<REPO_ROOT>\captures\sparrow2-ceva-tools-20261212\Sparrow2_CEVA\`

### Paquete 2 (TRACE32/VSCode, superconjunto del 1)
- Raíz: `<REPO_ROOT>\captures\sparrow2-ceva-trace32-20261212\Sparrow2_CEVA\`
- Instrucciones de descarga del investigador: `...\06_Agente_PC\Descargar_TRACE32.txt`
- VSIX (front-ends, NO desensamblan solos): `...\05_VSCode\VSIX\`
- Integridad: `...\04_Evidencias\Verificar.py` → 88 archivos, 0 incidencias.

### TRACE32 PowerView (motor operando-preciso + simulador CEVA-X)
- `.7z` descargado: `D:\Descargas\TRACE32_R_2026_09_000196294_windows.7z`  (2.151.082.187 B ≈ 2,15 GB)
- **MD5 = `C689152FABC30A5103C2FF6B42FC7887`** (coincide con el portal Lauterbach ✅).
- Destino previsto para extraer (vacío, creado): `<CEVA_ROOT>\TRACE32\`
- Componentes CEVA dentro del `.7z` (sin extraer): `t32mceva.exe` (simulador+depurador), `t32cevadislink.dll` (desensamblador), demos `demo\cevax\hardware\x1620`, `demo_x1622.a`, `startup_x1622.cmm`, `percxc323.per`, manual `files\pdf\debugger_cevax.pdf`.
- **Requiere** mantenimiento/licencia Lauterbach vigente (el portal pide ≥ Sep 2026). Cuenta de Felipe: ya abierta.

## 4. Pendiente / siguientes pasos sugeridos

1. **Instalar TRACE32** (extraer el `.7z` a `<CEVA_ROOT>\TRACE32\`, sin tocar hardware) y montar un `.cmm` que cargue `dsp_plain.bin` en el **ISS x1622** para desensamblar/simular con **operandos exactos**.
2. **Extraer LUT/tablas de coeficientes del tercero** (son **datos**, se extraen con exactitud; no sufren el muestreo `0x100`): candidata la rampa de 449 valores vista en el núcleo — probable curva de de-énfasis/ventana/ganancia. Objetivo: parámetros de diseño transferibles al demod del M7.
3. Con operandos resueltos, **caracterizar la cadena** del tercero (orden del filtro, método del discriminador FM, de-énfasis) para **de-arriesgar** la vía M7.

## 5. Reglas de trabajo (obligatorias para el relevo)

- **Rumbo sin cambio:** esto es conocimiento de confirmación; la vía productiva/publicable sigue siendo el **demod FM→CVBS en el Cortex-M7** (`framework/sdr/fm_*`). No copiar firmware DJI/tercero (no publicable); solo caracterizar.
- **Alcance por dispositivo:** solo tenemos **G3** (`e3t_zv902`, build `1400`/`1600`). No cambiar comportamiento de N3 ni de otros dispositivos no verificables.
- **No tocar hardware físico** (gafas) sin autorización explícita. Todo este frente es offline.
- **Evidencia pesada ignorada:** firmware, `.7z`, tablas de terceros van en `captures/` (ignorado). Al repo solo informes/hashes/manifiestos pequeños.
- **Documentar y commitear incremental:** bitácora propia en `docs/temas/`, `git add <tu archivo>` (nunca `-A`), commit por paso lógico. Distinguir siempre ✅ Confirmado / 🟡 Hipótesis / ❌ Descartado con ruta de evidencia.
- Python que lea artefactos de terceros: siempre con `-I`.

## 6. Prompt listo para pegar al agente de relevo

> Trabajas en el repo `<REPO_ROOT>` (rama `main`). Lee `docs/temas/HANDOFF_DSP_CEVA_TRACE32.md` y `docs/temas/DSP_CEVA_TOOLKIT.md` para el estado completo del frente DSP del Sparrow2 (CEVA-X/XC X1622). Tarea: instalar TRACE32 PowerView (el `.7z` ya descargado y verificado está en `D:\Descargas\TRACE32_R_2026_09_000196294_windows.7z`, extraer a `<CEVA_ROOT>\TRACE32\`, sin tocar hardware) y montar una sesión del simulador/desensamblador CEVA-X (`t32mceva.exe` + `t32cevadislink.dll`) que cargue nuestro firmware descifrado `captures\dsp-plain-alt-predsp\dsp_plain.bin` y desensamble con operandos exactos la región `0x3bc40`–`0x46000` (el núcleo propio del tercero). Objetivo final: extraer las LUT/coeficientes del filtro (son datos, extraíbles) y caracterizar la cadena (orden FIR, discriminador FM, de-énfasis) para alimentar el demod del M7 en `framework/sdr/fm_*`. Reglas: solo G3 `e3t_zv902`; no tocar hardware ni copiar firmware DJI/tercero; evidencia pesada en `captures/` (ignorado); documenta y commitea incremental en una bitácora propia de `docs/temas/`; marca ✅/🟡/❌ con ruta de evidencia.

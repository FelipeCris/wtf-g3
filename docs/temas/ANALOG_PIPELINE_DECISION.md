# Pipeline analógico G3 — decisión: front‑end M7 de AnalG3N + composición VOP por hardware

> **Fecha:** 2026‑12‑12 · **Alcance:** DJI Goggles 3 (`e3t_zv902`, fw `01.00.1600`,
> build `38460`, perfil `za530_pro`). · **Tipo:** registro de decisión + consolidación.
> **Diagrama visual:** [`docs/diagramas/dsp-pipelines.html`](../diagramas/dsp-pipelines.html)
> (5 rutas, interactivo, offline).

Este documento fija el **rumbo del pipeline analógico propio** tras comparar las
rutas conocidas, y recoge la **procedencia, atribución y riesgos** para cuando se
publique la investigación. No contiene código ni binarios de terceros: describe el
mecanismo y cita rutas.

---

## 1. Las 5 rutas (resumen) y la regla que las ordena

La señal cruza **dos chips** unidos por **USB 3.0 (5 Gb/s)**: el **módem Sparrow2**
(RF · RXDFE · **CEVA‑X1622 DSP + L1C** · **Cortex‑M7** de control) y el **SoC de las
gafas Exynos 9810** (**Cortex‑A53** · decoder HW H.265 · compositor + panel).

**Regla de latencia (clave FPV):** *demodular arriba (en el módem) y mandar poco por
USB.* El RXDFE entrega 15.36 MS/s (~65 ns/muestra); lo que decide la latencia es
**dónde** se demodula.

| Ruta | Dónde demodula | Latencia | Estado |
|---|---|---|---|
| **Stock DJI (digital)** | DSP: OFDM + FEC → H.265 → decoder HW | 🔴 ~20 ms | nativo |
| **Tercero (FM en el DSP)** | DSP del módem (firmware sellado) | 🟢 ~1–2 ms | no reproducible (TBIE/OTP) |
| **M7 «IQ crudo»** | lee IQ crudo en el M7 → host | ⛔ no cumple RT | **callejón** (250 ns/muestra, 3.8×; no cabe en USB) |
| **AnalG3N (M7 + LUT)** | **M7 con LUT `atan2` en ITCM** → FM‑S8 1 B/muestra | 🟢 ~4–5 ms | ✅ open‑source, 44–52 FPS en G3 |
| **Nuestra versión** | front‑end M7 de AnalG3N **+ composición VOP HW** | 🟢 ~3–4 ms | 🟡 diseño; pendiente HW |

El **M7 no es un callejón por sí mismo**: lo es el enfoque **ingenuo** de leer IQ
crudo. AnalG3N demostró que demodulando **en** el M7 (LUT), sí llega a tiempo real.

---

## 2. La decisión

**Nuestro pipeline analógico = el front‑end de AnalG3N + nuestra salida de vídeo por
hardware + arranque sin parchear binarios stock.** No es un algoritmo nuevo: es su
captura con nuestra composición.

### 2.1 Qué adoptamos de AnalG3N (`✅ Confirmado` en su repo, a reverificar clean‑room)

1. **Demodulación FM + MRC coherente en el Cortex‑M7** con **LUT `atan2` 6×6 en ITCM**
   (0 wait‑states) y Thumb‑2 → emite **FM‑S8 (1 B/muestra)** en vez de IQ crudo (8 B).
   Resultado: la demod queda **arriba** y el USB deja de ser el cuello
   (15.36 MB/s color caben; 122.88 del IQ crudo no).
2. **Parche L1C2 de RX continuo 100 %** (`rx_state==2`, rango `0x7302a710..0x7302a890`):
   elimina los silencios de escaneo O4 (~60–480 ms).
3. **MRC de 2 antenas (ANT2+ANT3) coherente** por producto conjugado ponderado por
   `|A|²/|B|²` (+3–6 dB SNR). **Confirma lo que antes teníamos como 🟡 hipótesis**
   (anillo de 8 B/instante usable como `[A, B]` limpio a `bw=4`).
4. **Bulk IN asíncrono** (32 URB de 3072 B) para absorber el framing `2048 B + ZLP`
   del G3 (~28 MB/s vs ~16 síncrono).
5. **Dirección SHARERAM correcta en G3** (`IQ_DUMP_DST = 0x73278000`, no el rango N3
   `0x731d8000`): corrige un bug latente de nuestro `framework/sdr/s2_ap_hook.c`.

### 2.2 Qué aporta lo nuestro (diferencia real)

1. **Salida por plano VOP de hardware** (`framework/sdr/dji_vop_display.c`: ioctls
   `/dev/dji_display` + `/dev/ion`, plano `VIDEO0`, escalador HW `SET_SCALE`, NV12) →
   **0 % CPU en escalado/composición**, frente al escalado 3× por NEON de AnalG3N.
   Menos carga de CPU y menos jitter de presentación. 🟡 **Sin prueba en gafas.**
2. **Arranque sin modificar binarios stock** (`ro.boot.json` → `self_lib`, sin tocar
   `gps.default.so`), frente al parche de 18 B de AnalG3N. 🟡 Estabilizando la carga
   (ver `temas/SESION_HW_LOADER_20261209.md`).

### 2.3 Estado (✅ adoptado / 🟡 pendiente)

| Pieza | Estado |
|---|---|
| Front‑end M7 (demod+MRC+LUT, L1C2, URB async) — **diseño adoptado** | 🟡 reimplementar/reverificar clean‑room; corregir `IQ_DUMP_DST` G3 |
| Composición VOP HW (`dji_vop_display.c`, 140/140 tests host) | 🟡 pendiente de prueba en gafas |
| Arranque `ro.boot.json` sin parches | 🟡 estabilizando (reinicios de `dji_glasses`) |
| MRC 2 antenas coherente | ✅ confirmado (AnalG3N); adoptar |
| Latencia real (glass‑to‑glass) | 🟡 solo estimada; medir en gafas |

---

## 3. Procedencia, clean‑room y atribución (para publicar)

- **AnalG3N** = `https://codeberg.org/yi5/AnalG3N` (autor `0x796935`, **MIT**, fork de
  **`LAP87/OpenDJI`** `https://github.com/LAP87/OpenDJI`, **MIT**). Analizado en
  **solo lectura / estático**: 0 compilaciones, 0 ejecuciones, 0 acciones contra HW.
  Análisis completo en [`ANALG3N_ANALISIS_GEMINI.md`](ANALG3N_ANALISIS_GEMINI.md).
- **Regla de adopción (clean‑room):** no copiar bloques de código al por mayor.
  Describir el principio, **reverificar en nuestros dumps/hardware** y **citar**
  AnalG3N y OpenDJI como trabajo previo. Si algún día se vendoriza algún archivo MIT
  literal, preservar `LICENSE`/`NOTICE`, atribuir a `LAP87` y `0x796935`, y registrar
  el commit exacto en `framework/mods/PROVENANCE.md`.
- **Nunca** incorporar los binarios precompilados de `installer/payload/` del repo
  externo (artefactos no auditados; además viola la política de binarios ligeros).

### Riesgos heredados detectados (no arrastrarlos)

- ⚠️ **`log_cleaner.h` de AnalG3N borra `/blackbox/system` recursivo** → en una G3 con
  the third-party framework instalado destruiría sus ELF/estado. **No ejecutar ni adoptar ese limpiador.**
- ⚠️ El doc upstream `sparrow2-g3-live-surface-scan.md` lleva **seriales reales**
  (`chip_sn`/`board_sn`/`production_sn`) del autor: no copiarlo al repo público.
- El hook M7 tiene **techo de 16 KiB** (AnalG3N a 16 235/16 384 B): cuidado con el
  tamaño al reimplementar.

---

## 4. El DSP del Sparrow2 — firmware modificado por *bypass*, no por re‑firma

Antes aquí decía "no viable (callejón/brick)". Eso **mezclaba dos afirmaciones
distintas**; la corrección (verificada en vivo, 2026‑12‑10/11) es:

- **Re‑firmar o tocar OTP del Sparrow2 = NO viable (brick).** El firmware del módem va
  firmado RSA‑3072 (PRAK) + cifrado TBIE con la clave en **OTP**; nadie la tiene.
  Forjar una firma o reescribir/reflashear OTP wedgea el módem. Esa vía sí está
  descartada. Ver `SEALED_OBJECT_RE.md` y la memoria `tbie-otp-callejon-y-brick`.
- **Correr un DSP modificado = SÍ viable y reproducible (parche en RAM, volátil).** No
  hace falta la clave: se **neutraliza la verificación de firma de la LK con un parche
  en RAM por UART** (Candidato #2 quirúrgico: `mb 0x6110b1b9 0xe7` + `mb 0x6110b200 0x04`
  / `0x6110b201 0xe0`) y el módem carga un `dsp.img` no‑stock. Reproducido y volcado en
  claro (stock y tercero). Herramienta: [`../../framework/sdr/Invoke-AltModemBringup.ps1`](../../framework/sdr/Invoke-AltModemBringup.ps1).
  Detalle en [`ALT_MODEM_BRINGUP.md`](ALT_MODEM_BRINGUP.md), [`LK_BYPASS_PATCH.md`](LK_BYPASS_PATCH.md)
  y [`LK_VERIFY_BYPASS.md`](LK_VERIFY_BYPASS.md).
- **Cifrado sin la clave = el chip como oráculo.** Con la firma bypasseada el módem
  descifra cualquier ciphertext; de ahí se recupera keystream y se arma
  `cipher = nuestro_código XOR ks`. Es la misma capacidad que usamos para volcar en
  claro. Ver [`DSP_ISA_RE.md`](DSP_ISA_RE.md) (Hallazgo 12).

Por tanto, el RE del DSP CEVA‑XC (desensamblador seewa‑eks + ISS TRACE32 + pseudocódigo)
no es solo conocimiento del PHY: es **la base para fabricar nuestro propio DSP
modificado**. La ruta "FM en el DSP" es además la de **menor latencia** de la tabla §1
(~1–2 ms). Detalle en [`DSP_CEVA_TOOLKIT.md`](DSP_CEVA_TOOLKIT.md),
[`DSP_CEVA_PSEUDOCODE.md`](DSP_CEVA_PSEUDOCODE.md) y [`HANDOFF_DSP_CEVA_TRACE32.md`](HANDOFF_DSP_CEVA_TRACE32.md).

> **Nota de alcance:** la §2 (M7 + VOP) sigue siendo la ruta de producto adoptada; la
> vía DSP‑modificado es un frente paralelo autorizado por Felipe (2026‑12‑12), no un
> reemplazo de esa decisión.

---

## 5. Publicación de la investigación (intención de Felipe, 2026‑12‑12)

Felipe planea **publicar todo lo encontrado**. Antes de hacer público cualquier
contenido, se aplican los gates ya acordados del repositorio (no son opcionales):

- **Secretos fuera de git:** IDs/seriales/tokens viven en el keyvault local
  (`secrets/`), nunca en git. **El historial aún contiene secretos** → *scrub
  pendiente* antes de abrir el repo. Ver `repo-publico-keyvault-secretos` (memoria).
- **Scrub de "the third-party framework":** al publicar, "the third-party framework" se reemplaza por "el framework de
  terceros"; nunca como inspiración. (En desarrollo interno no importa.)
- **Atribución de terceros:** AnalG3N/OpenDJI (MIT) citados; sin binarios de terceros.
- **Política de archivos:** respetar `.gitignore` y el límite de **5 MiB/archivo**;
  firmware/dumps/capturas se quedan en carpetas ignoradas.
- **Alcance por dispositivo:** solo afirmar lo verificable en G3; N3/V2 como metadato
  no verificado.
- **Qué es publicable (modelo WTFOS):** la **investigación, el método y nuestro propio
  código/parches/herramientas SÍ se publican** — incluido *cómo* modificamos el DSP para
  que funcionara. Lo que **no** se publica es la **imagen de firmware** (ni el `dsp.img`
  stock de DJI ni nuestra imagen modificada, que injerta código de DJI): igual que WTFOS
  entrega parches y tooling, no los blobs de DJI. No es una línea ética contra el trabajo;
  es higiene de copyright y la política de binarios ya vigente (decisión de Felipe,
  2026‑12‑12).

➡️ **Pendiente antes de publicar:** decidir el alcance (¿repo actual saneado, o un
repo público nuevo con historial limpio?) y ejecutar el scrub de historial. No
realizado en esta sesión.

---

## 6. Enlaces

- Diagrama: [`../diagramas/dsp-pipelines.html`](../diagramas/dsp-pipelines.html)
- AnalG3N (análisis): [`ANALG3N_ANALISIS_GEMINI.md`](ANALG3N_ANALISIS_GEMINI.md)
- Productor del tercero: [`FMS1_PRODUCER_RE.md`](FMS1_PRODUCER_RE.md)
- IQ crudo al A53 y presupuesto de ancho de banda: [`ANALOG_RAW_A53.md`](ANALOG_RAW_A53.md)
- Techo del M7 por muestra: [`FM_S8_M7_RATE.md`](FM_S8_M7_RATE.md)
- Arquitectura del framework propio: [`FRAMEWORK_PROPIO_ARQUITECTURA.md`](FRAMEWORK_PROPIO_ARQUITECTURA.md)
- DSP CEVA: [`DSP_CEVA_TOOLKIT.md`](DSP_CEVA_TOOLKIT.md)

---

## Commits

| Hash | Asunto |
|---|---|
| (este) | docs(analog): decision pipeline AnalG3N front-end + VOP HW; gates de publicacion |

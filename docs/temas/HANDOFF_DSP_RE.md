# HANDOFF — RE del analógico del tercero / DSP del Sparrow2

> Punto de corte limpio (2026-12-10 noche). Todo commiteado y publicado. Documento autocontenido:
> leyendo ESTO + la memoria [[tercero-analogico-dsp-propio]] se reanuda sin releer la sesión entera.
> Detalle por tema en `ALT_MODEM_BRINGUP.md`, `LK_BYPASS_PATCH.md`, `LK_VERIFY_BYPASS.md`,
> `SEALED_OBJECT_RE.md` (abrir solo si un paso lo necesita). Supera las incógnitas de
> `HANDOFF_SEALED_OBJECT.md`, ya resueltas.

> ⚠️ **ACTUALIZACIÓN (2026-12-10, reanudación) — ver [DSP_ISA_RE](DSP_ISA_RE.md):** el "muro de la ISA"
> (§4) partía de un artefacto mal identificado. Los volcados `dsp.bin` en `0x73200000` **no son el DSP
> descifrado**, son el **buffer IQ del RXDFE** (int16 ±1448, 4 cadenas, idéntico stock↔tercero). **El
> código descifrado del DSP nunca se observó** y casi con certeza **no es volcable desde el lado AP** (PM
> privada; descifrado en-chip con TBIE/OTP). Sobrevive lo válido: `ap/cp/l1c`=stock y `dsp.img` **cifrado**
> +122 KB (ciphertext-diff). Identificar la ISA / RE del demod FM/CVBS está, por tanto, tras el mismo muro
> de silicio que a los proyectos públicos. La vía independiente I/Q→A53/M7 no necesita ese código.

## 1. QUÉ BUSCAMOS (objetivo)
- **Meta del proyecto:** capacidad propia y abierta de **vídeo analógico** en las G3 (`e3t_zv902`,
  fw 1600/38460), con buena calidad (color, fluido).
- **Meta de este hilo:** entender **cómo el framework de terceros logra analógico fluido** para decidir
  si nos conviene **replicar su método** (cargar un DSP modificado en el módem) o seguir nuestra **vía
  independiente** (recibir I/Q crudo y demodular en el A53 / discriminador en el M7). Hoy ya entendemos
  su método completo; falta decidir/ejecutar el aprovechamiento.

## 2. DÓNDE ESTAMOS (estado actual) — ✅ mecanismo del tercero RESUELTO
Confirmado en vivo y **reproducido por nosotros**:
1. Cargan el perfil **stock `za530_pro` build 2024-12-11** (venía en OTA 01.00.1300; ya no en 1400/1600).
2. `ap/cp/l1c` casi intactos (ap con un parche minúsculo ~0x65c). **El DSP = base stock (~164 KB) +
   ~200 KB finales reescritos/añadidos = su cadena FM→CVBS.** La "salsa" está toda en ese DSP.
3. Cifran su código **sin la clave TBIE** reusando el **keystream** del stock (copian `wrapped_key`/nonce;
   keystream = stock_cifrado XOR stock_plano). TBIE = cifrado de flujo.
4. La firma PRAK ya no cuadra ⇒ **saltan la verificación** del bootloader (LK) con un parche en RAM.
5. El módem descifra y corre el DSP modificado → CVBS. Todo **volátil** (apagar/encender = stock).

## 3. EN QUÉ AVANZAMOS (hitos de hoy, todo verificado)
- ✅ Identificado el origen: stock DJI 2024-12-11, no firmware "a medida" ni magia.
- ✅ Aislada la modificación: **solo el DSP**, en sus ~200 KB finales (diff OFFLINE de los cifrados,
  fiable por keystream compartido).
- ✅ Derivado y verificado (byte a byte) el **parche de bypass** de la auth de la LK (Candidato #2).
- ✅ Volcado **descifrado** del firmware del tercero y del stock (para comparar).
- ✅ Entendido el porqué de la cabecera copiada: **reúso de keystream para cifrar sin la clave**, no la
  firma (que se bypassea). ⇒ nosotros también podríamos forjar un DSP propio.
- ✅ Herramienta reproducible (`Invoke-AltModemBringup.ps1 -VerifyBypass ...`) + utilidades de RE del LK.

## 4. QUÉ FALTA / PENDIENTE (siguiente paso)
1. **MURO ACTUAL — identificar la ISA del DSP** para leer/escribir esos ~200 KB: sin cadenas, entropía
   ~6.5 (tipo coeficientes), **NO ARM**. Plan: subagente exploratorio sobre los ~200 KB del DSP del
   tercero; comparar contra familias de DSP de SoCs de comms (Xtensa/HiFi/CEVA…), buscar tablas de
   vectores/constantes, cruzar con cómo el **L1C (ARM)** comanda al DSP (protocolo de carga/ABI).
   Honesto: RE abierto, puede no cerrar.
2. (Depende de 1) **Forjar un DSP propio**: tenemos stock_cifrado + stock_plano ⇒ keystream; con código
   DSP propio podríamos cifrarlo y cargarlo con el bypass.
3. Sub-pregunta abierta: cómo cifran la cola +122 KB (offsets > 244800, sin keystream stock ahí).
4. **Decisión de rumbo:** replicar su DSP (depende de 1-2) vs seguir la vía independiente I/Q→A53/M7.

## Artefactos locales (ignorados por git; NO subir firmware de DJI)
- Firmware del tercero DESCIFRADO: `captures/sparrow2-plain-alt-20261210-225616/` (dsp/l1c/cp/ap).
- Stock descifrado: `...-220021/` (1600) y `...-230420/` (2024-12-11, baseline OTA1300).
- Código LK descifrado: `captures/sparrow2-plain-stock-20261210-222917/lk_bllk.bin` (87088 B, @0x61100000).
- Cifrados: tercero `captures/thirdparty-modem-imgs-20241211/`, stock-1300 `captures/scratch/stock1300/`.
- Logs: `framework/sdr/build/logs/dump-*.log`.

## Cómo reanudar en gafas (requiere autorización de Felipe; él conecta/desconecta — ver
[[felipe-desconecta-gafas]])
- Una vez en PC: `& '<REPO_ROOT>\framework\sdr\Invoke-AnalogRfG3.ps1' -Phase build` (die_probe).
  En gafas: ADB root + Permissive (`Test-LoaderOnHardware.ps1 -Phase verify`).
- Volcar firmware del tercero descifrado (bypass #2, verificado):
  ```powershell
  $alt='<REPO_ROOT>\framework\sdr\Invoke-AltModemBringup.ps1'
  & $alt -Phase dump-plain -ImgSet alt -VerifyBypass 'mb 0x6110b1b9 0xe7','mb 0x6110b200 0x04','mb 0x6110b201 0xe0' -Yes
  ```
  Otros builds: `-ImgDir <carpeta+SHA256SUMS>` y `-DspRegion 0x<tam>` (tercero 0x5a000, stock-1300 0x3c000).
- ⚠ El volcado lee **RAM viva** (código estable, datos ~1% varían). Para comparar QUÉ cambió, usar el
  **diff de los cifrados** (offline), no los volcados.

## Reglas (no negociar)
- **Nunca** OTP/reflash del Sparrow2 (`burn_otp_sparrow2*`, `cmpu_otp`, `pro_sparrow2*`, reflash pigeon):
  brick. Todo lo hecho es RAM volátil, restaurable apagando/encendiendo.
- Firmware de DJI (dumps/imágenes) **no va al repo**: solo hashes/offsets/manifiestos. 5 MiB/archivo;
  nada de `git add -f`/`-A`/`--no-verify`.
- Clave TBIE sigue sin estar; no perseguir descifrado fuera del módem ([[tbie-otp-callejon-y-brick]]).

## Prompt listo para pegar en la sesión nueva
> Retomamos el RE del analógico del tercero en la G3. Lee `docs/temas/HANDOFF_DSP_RE.md` y la memoria
> `tercero-analogico-dsp-propio` (no hace falta releer más). Mecanismo ya resuelto: stock za530_pro
> 2024-12-11 con el DSP reescrito en sus ~200 KB finales (FM/CVBS), cargado saltando la auth de la LK
> + reúso de keystream. Tengo el firmware del tercero y el stock descifrados en `captures/` y el bypass
> reproducible. **Objetivo:** identificar la ISA del DSP y hacer RE de esos ~200 KB. Empieza con
> análisis estático offline; pídeme conectar las gafas solo si hace falta un volcado nuevo.

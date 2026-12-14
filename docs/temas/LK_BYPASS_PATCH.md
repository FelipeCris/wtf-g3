# LK_BYPASS_PATCH — parche(s) mínimos de consola LK para forzar que la LK 1600 CARGUE imágenes IM*H cuyo verify FALLA

> Frente: derivar el/los `mb`/`mh` **mínimos** (parche en RAM, volátil, solo análisis) que hacen que
> el bootloader LK del Sparrow2 **acepte y copie al destino** las 4 imágenes alternativas
> (`dsp/l1c/cp/ap`, build 2024-12-11) pese a que su verificación de **firma (RSA-3072)** y/o
> **checksum** falla. Objetivo: volcar su plaintext con `Invoke-AltModemBringup.ps1 -Phase dump-plain
> -ImgSet alt -VerifyBypass ...`. Rama `research/lk-bypass-patch` (worktree aislado). Solo análisis
> estático (capstone Thumb). NO se tocó hardware ni adb.
>
> Partida (del coordinador, ver `LK_VERIFY_BYPASS.md`): LK descifrado
> `captures/sparrow2-plain-stock-20261210-222917/lk_bllk.bin` (87088 B, base 0x61100000, Thumb,
> sha256 `03e31756…`). Función de verificación con epílogo único @0x6110b20c (devuelve r5).

## Herramientas (en esta rama, `framework/sdr/`)

- `lk_dis.py` — desensamblador puntual Thumb de un rango (base 0x61100000).
- `lk_xref.py` — barre cada offset par y lista llamadas (bl/b/beq/bne) a direcciones objetivo.
- `lk_check_patch.py` — decodifica con capstone los bytes de parche propuestos y confirma la
  instrucción resultante (evita el error de confundir rangos de offset condicional vs incondicional).

---

## ✅ Hallazgo 1 — DÓNDE ocurre la copia al destino: en el CALLER (handler fastboot), gated por el return del verify. NO hay bucle de copia por bloques.

Cadena de llamadas (confirmada con `lk_xref.py` + `lk_dis.py`):

```
handler fastboot flash  @0x6110bc86
  └─ bl 0x6110bb70  @0x6110bca6   (F2: verify + log "Secure image verify failure")
        └─ bl 0x611038bc @0x6110bb88   (F1: dispatch verify, devuelve el resultado sin tocar)
              └─ bl 0x6110b078 @0x611039c4   (se_verify_image: firma/checksum, devuelve r5)
```

**El handler (`0x6110bc86`) hace la copia DESPUÉS de que el verify devuelva 0:**

```
0x6110bca6: bl   0x6110bb70        ; F2 verify (0=OK, -1=fail)
0x6110bcaa: mov  r4, r0
0x6110bcac: cbz  r0, 0x6110bcbe    ; <-- si verify==0 (OK) salta a la acción; si no:
0x6110bcae: mov.w r0, #-1
0x6110bcb2: ldr  r1,[pc,#0xd0]     ; "verify ap image secure fail" / "Verify failed."
0x6110bcb4: bl   0x611070e8        ; log
0x6110bcb8: mov.w r4, #-1
0x6110bcbc: b    0x6110bd76        ; ABORTA (no copia)  -> se lee RAM residual
0x6110bcbe: subs r5, #0xa          ; verify OK: r5 = índice de comando
0x6110bcc0: cmp  r5, #0xa
0x6110bcc2: bhi  0x6110bd76
0x6110bcc4: tbb  [pc, r5]          ; <-- despacho a la acción de flash/copia (tabla @0x6110bcc8)
```

- El `tbb @0x6110bcc4` es la **misma tabla** cuyo byte `0x6110bcc9` parchea el no-chain
  (`mb 0x6110bcc9 0x57`): entrada→`0x57`·2+0x6110bcc8 = `0x6110bd76` (retorno, "no-chain"). Confirma
  que este ES el handler de flash y que la copia/acción vive aquí, tras el `cbz` del verify.
- ✅ **No existe un bucle de descifrado+copia por bloques dentro de `se_verify_image`.** El único
  "back-edge" interno (`beq 0x6110b12a` tras la firma OK) converge en `bl 0x61103a14`, que es un
  **stub**: `0x61103a14: movs r0,#0 ; bx lr` (devuelve 0 siempre). No itera ni copia.
- ⇒ **Conclusión:** la copia está gated **solo por el valor de retorno** de `se_verify_image`
  (propagado por F1→F2→handler). **Forzar `se_verify_image` a devolver 0 basta** para que el handler
  ejecute la acción de flash/copia al destino. Coherente con la RETRACTACIÓN de `ALT_MODEM_BRINGUP.md`
  ("la LK solo copia tras Verify success; con verify failure el destino no se escribe").

## ✅ Hallazgo 2 — Estructura de `se_verify_image` (0x6110b078..0x6110b210) y sus puertas

Devuelve `r5` por el epílogo único **0x6110b20c** (`mov r0,r5 ; add sp,#0x38 ; pop {...,pc}`). Todas
las rutas de error hacen `b 0x6110b20c` con `r5<0`. Puertas relevantes para las imágenes alt (que
pasan la estructura y fallan solo cripto, según los logs):

- **Firma RSA-3072:** `bl 0x6110acd0` @0x6110b1b2 (r1=0x180=384B firma, r3=0x20) →
  `cmp r0,#0` @0x6110b1b6 ; `beq 0x6110b12a` @0x6110b1b8 (éxito) / si no → `mvn r5,#9` (-10/"failed
  to auth the image") @0x6110b1c4 → epílogo.
- **2.º verify:** `bl 0x6110ada8`/`0x6110ae64` @0x6110b1da/d4 → `mov r5,r0 ; cbnz r0,0x6110b20c`
  @0x6110b1de-e0 ; `bpl 0x6110b20c` @0x6110b1e4. (Los logs alt NO muestran fallo aquí: pasa.)
- **Checksum:** `bl 0x6110c110` ×2 + `add r0,r6` ; `cbz r0,0x6110b20c` @0x6110b200 (éxito, r5 ya 0) /
  si no → `mvn r5,#0xa` (-11/"checksum verify failed") @0x6110b208 → epílogo.

Los logs del volcado alt muestran "failed to auth the image" (firma) y/o "checksum verify failed":
exactamente las dos puertas de arriba.

---

## ✅ Parche(s) — ordenados por confianza

Todos son parches en **RAM** vía consola LK (familia `mb`/`mh`, igual que el no-chain ya validado),
aplicados **antes** de escenificar las imágenes (van como `--pre-cmd` extra, después del no-chain).
Bytes verificados con `lk_check_patch.py`. Thumb, little-endian.

### ⭐ Candidato A (confianza ALTA, #1) — forzar el epílogo a devolver 0

Un solo punto, cubre **firma + checksum + 2.º verify + estructura** de golpe (todas las rutas pasan
por el epílogo). Es el más robusto: literalmente sobreescribe el valor de retorno.

| Dirección | Instr. original | bytes orig → nuevos | Instr. nueva |
|---|---|---|---|
| `0x6110b20c` | `mov r0, r5` | `28 46` → `00 20` | `movs r0, #0` |

Comandos `-VerifyBypass` (dos `mb`, equivalen a `mh 0x6110b20c 0x2000`):

```
-VerifyBypass 'mb 0x6110b20c 0x00' 'mb 0x6110b20d 0x20'
```

### Candidato B (confianza ALTA, #2, más quirúrgico) — neutralizar solo las dos puertas cripto

Deja intactas las comprobaciones de estructura (-1..-8); solo fuerza firma y checksum. Útil como
contraste o si se prefiere no tocar el retorno global. Requiere 2 escrituras (una de 1 byte + una
halfword).

| Dirección | Instr. original | bytes orig → nuevos | Instr. nueva | Efecto |
|---|---|---|---|---|
| `0x6110b1b8` | `beq 0x6110b12a` | `b7 d0` → `b7 e7` | `b 0x6110b12a` | firma siempre "OK" (salta incondicional al camino de éxito) |
| `0x6110b200` | `cbz r0,0x6110b20c` | `20 b1` → `04 e0` | `b 0x6110b20c` | checksum siempre "OK" (r5 ya es 0 ahí) |

> ⚠️ El byte de la puerta de firma es `mb 0x6110b1b9 0xe7` (solo el 2.º byte: `d0`→`e7`). **No** vale
> `0xe0`: `beq` (condicional T1) y `b` (incondicional T2) interpretan el offset de forma distinta;
> `b7 e0` saltaría a `0x6110b32a` (erróneo). Verificado: `b7 e7` = `b 0x6110b12a`.

Comandos `-VerifyBypass`:

```
-VerifyBypass 'mb 0x6110b1b9 0xe7' 'mb 0x6110b200 0x04' 'mb 0x6110b201 0xe0'
```

### Por qué el parche NO impide la carga (riesgo)

- ✅ La copia/descifrado al destino está en el **handler** (`0x6110bc86`), tras el `cbz` del return
  del verify; **no** dentro de un bucle gated por la firma. Al forzar return 0, el `cbz 0x6110bcac`
  salta a la acción de flash (`tbb @0x6110bcc4`) y la LK copia la imagen a su destino. (El no-chain
  `mb 0x6110bcc9 0x57` solo desvía el comando que encadena el AP-boot al retorno; las copias de las
  otras particiones proceden — por eso el volcado stock sí salió descifrado y válido.)
- ✅ Candidato A no omite ninguna salida escritura de parámetros útil: las imágenes alt **pasan** la
  estructura (-1..-8), así que los `str` de salida (p.ej. `[sb]` @0x6110b122) ya ocurren; A solo
  cambia el valor devuelto en el epílogo.
- 🟡 Coherencia de caché: el parche escribe en la misma región de código LK que el no-chain
  `mb 0x6110bcc9` (validado en bringup G3 38460), por la misma consola; se asume el mismo
  comportamiento de escritura efectiva. (Marcado 🟡 "verificar en gafas" por analogía, no probado aquí.)
- ✅ Todo RAM volátil: `sparrow2_lk_dump.py` restaura `setprop dji.sdrs_agent_service 1`; apagar y
  encender vuelve a stock. **Nada** a flash/OTP.

## Experimento de validación (lo ejecuta el coordinador, con autorización de Felipe)

1. `& $alt -Phase dump-plain -ImgSet alt -VerifyBypass 'mb 0x6110b20c 0x00' 'mb 0x6110b20d 0x20' -Yes`
   (Candidato A; #1).
2. **Éxito** = las 4 imágenes (`dsp/l1c/cp/ap`) dan `Verify success` en el log de consola LK, la LK
   copia al destino, y el volcado `-ImgSet alt` **DIFIERE** del `-ImgSet stock` (baseline válido) y
   del residual (hoy salen iguales por el verify failure).
3. Si A no diera las 4 `Verify success`, probar Candidato B:
   `-VerifyBypass 'mb 0x6110b1b9 0xe7' 'mb 0x6110b200 0x04' 'mb 0x6110b201 0xe0'`.

## Estado

- ✅ Copia al destino localizada (handler `0x6110bc86`, `tbb @0x6110bcc4`, gated por `cbz` del return
  del verify). No hay bucle de copia por bloques (stub `0x61103a14`).
- ✅ Parche A (epílogo return 0) y parche B (firma+checksum) derivados, con bytes verificados.
- 🟡 Validación en gafas pendiente (la ejecuta el coordinador).

## Commits

| Hash | Asunto |
|---|---|
| `f73d3a1` | feat(lk): utiles de RE Thumb para el bypass de verify de la LK (desensamblador, xref, check de parche) |
| (este) | docs(lk): bitacora LK_BYPASS_PATCH — copia en el caller; parche A (return-0) y B (firma+checksum) |

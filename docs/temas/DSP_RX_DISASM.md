# DSP RX · desensamblado estático en G3

> **Vigente desde §7**. Para esta imagen, usar el perfil de desensamblado
> **CEVA-XC4500**. Los resultados X1622 de §§2–6 son históricos.
> ❌ 0x20e3c es interior al bundle. El PC de inicio es **0x20e34**.

## 1. Identidad y plan (2026-12-14)

✅ Confirmado con `Get-FileHash`, `Get-Item` y `git check-ignore`. La imagen local
`captures/scratch/mintest/dsp_plain_real.bin` mide 255040 B y está ignorada.
SHA-256 `f38f23291510c2852036e8ec47c0837d250a4da32f50e5d80caf88ce39fb1a6a`.
Los offsets de esta bitácora son bytes del archivo salvo indicación expresa.

✅ El literal en `0x2fc2c` imprime cuatro enteros (tipo de beacon, ID PHY, timestamp y
longitud de payload). El de `0x2fa68` compara subportadoras con `ss_ind`.
🟡 Ninguno identifica por sí solo punteros IQ ni demuestra que el cálculo Wi-Fi procese RX.
`DSP_ISA_RE.md` §17 y `DSP_FIRMWARE_FORGE.md` distinguen usos de la RAM según la fase.

Plan offline según `DSP_RX_RECON.md` y `ALT_MODEM_BRINGUP.md`. Verificar alineación
y destinos con el decodificador local, contrastar referencias y llamadas, y separar
las funciones observadas de las hipótesis sobre diversidad y contrato IQ.

## 2. Páginas y vectores

✅ Cabeceras LE32 (tipo, longitud, destino) en bloques de 32 B. Ejemplos
`0x2040 → (1,0x1000,0x2000)`, `0x2b560 → (1,0x980,0x2b000)`,
`0x2bf00 → (1,0x520,0x73340000)`, `0x2e480 → (2,0x1000,0x3400)`,
`0x2f4a0 → (2,0x1000,0x4400)`. La cabecera esperada en `0x1020` es
ilegible. Se excluye como evidencia directa el intervalo archivo `[0x1000,0x1040)`.
Para un parcel en PM, archivo = cabecera + 32 + ((PC − destino) XOR 14).
Así se invierten los ocho parcels LE16 de cada bloque de 16 B. En DM los bytes
conservan el orden y se omite el XOR. DM de `0x2fa68` = `0x49a8`, DM de `0x2fc2c` = `0x4b6c`.

✅ `framework/sdr/dsp_re/asm_oracle.py`, SIM X1622, sobre PM reconstruida.
Para estos `brr{t}` con extensión nula, el destino es PC del inicio del bundle
+ 2 × ((palabra de salto >> 7) & 0x3fff). Ejemplo en PC `0x40`,
`0x9aa1691f` aporta `0x2d2`. La fórmula aquí solo cubre la muestra positiva.

| Vector PM | Destino PM | Evidencia |
|---|---|---|
| 0x40 / 0x60 | 0x5e4 / 0x5e8 | SQ.reti / SQ.retn |
| 0x80 / 0x140 / 0x180 | 0x6484 / 0x68a6 / 0x68aa | SQ.brr, rol abierto |
| 0x200 / 0x240 / 0x280 | 0x5ec / 0x618 / 0x644 | call 0xf80, rst imaskt, eint, brr 0x670 |
| 0x20 / 0xc0 / 0x100 / 0x1c0 / 0x2c0 | propio PC | SQ.brr al mismo PC |

❌ El conteo lineal de 49 stubs no delimita la tabla. Archivo `0x2ee` es PC
`0x2c0` (autosalto). `0xdf2` y `0xf48` son partes de palabras que el ISS
marca undef. `0xf4e` cae en el salto condicional PM `0xf1c → 0x113c`.
Hay código desde PM `0x2d0`, con llamadas a `0x733403c2` y `0x73340000`,
ambas en la página adicional. 🟡 El listado SIM contiene instrucciones sin
resolver. No inferir semántica de las filas undef ni de los registros del ISS.

## 3. Referencias y entradas PM

✅ En el patrón de diagnóstico con llamada absoluta a `0x41c8`, la extensión
`F800 H` y el par `F3B4/F3B5 L` permiten reconstruir DM como
`(H << 12) | ((op & 1) << 11) | (L >> 5)`. En PM `0x235c6`, H=4,
op=F3B4 y L=AC80 dan DM `0x4564`. La validación es la coincidencia con
comienzos de cadenas de ambas páginas. El ISS muestra otra interpretación
del operando LS1. No se deduce el registro solo de esa lectura.
El offset de archivo de la tabla señala **el primer parcel**, no el comienzo
de un intervalo contiguo de instrucciones.

| Función o bloque | Entrada PM | Archivo | Referencia PM → DM | Rol y evidencia |
|---|---|---|---|---|
| ✅ algo_sync_prsch_peak_search | 0x16848 | 0x16b26 | 0x1691e → 0x4084 | Pico PRSCH. Call en 0x17612 |
| ✅ algo_sync_prsch_coarse_timing | 0x16a62 | 0x16d4c | 0x16b2e / 0x16c32 → 0x40b4 / 0x40ec | Temporización. Call en 0x173f8 |
| ✅ Rutina con AlgoSyncBinComp | 0x23244 | 0x236ca | 0x235c6 → 0x4564 | También comprueba FFT en 0x232ea. Call en 0x13768, ret 0x236fa |
| ✅ algo_conj_len16x_in_place | 0x23846 | 0x23cc8 | 0x238ec → 0x4590 | Call en 0x165d8. Bucle bkrep 0x23944 → 0x2395e, ret 0x239a2 |
| ✅ Validación subc_num / ss_ind | 0x273a8 | 0x278a6 | 0x274c4 / 0x275ca → 0x49a8 | Entre ret 0x273a2 y 0x279d6. Llama repetidamente a 0x26f76 |
| ✅ Rutina con RS_Gen | 0x279d8 | 0x27ed6 | 0x27c08 → 0x49c8 | Call en 0x27e9e, ret 0x27e80 |
| 🟡 Control RTK/BCH | 0x19c5e | 0x19f90 | 0x1a02c → 0x4210 | Error de detección RS. No atribuido a SymbDet |
| 🟡 Selector RS | 0x27f0e | 0x28400 | 0x27ff4 → 0x4a80 | brar r3 en 0x27f4e. Tabla DM 0x4a5c (archivo 0x2fb1c) con destinos de 0x27f52 a 0x27f92 |

🟡 El patrón no resuelve SymbDet (DM 0x4120), PuxchRsCheck (0x49e8),
SyncRsCheck (0x4a10) ni SrsRsCheck (0x4a34). No asignarles las funciones vecinas.
En 0x27a08 la codificación de call `DB7C EA5F` con extensión 4 apunta a
0x273a8 por analogía con llamadas directas. El bundle completo da undef.
La asociación con generación de referencias debilita la hipótesis MRC en ss_ind.

🟡 El literal Wi-Fi DM 0x4b6c se reconstruye en el bundle PM 0x29fc6
(H=4, F3B5, L=6D83). Entra en una rama de la función 0x29daa
(archivo 0x2a2e4, puntero LE32 en 0x3a950). Pendiente delimitar la rama y
comprobar si recibe muestras o solo campos del mensaje.

## 4. IPC y RAM compartida

✅ En PM 0x29fb6 se compara a9 con 0xc453. El salto condicional de
0x29fc6 a 0x2a256 comparte bundle con la referencia DM 0x4b6c.
La continuación secuencial **PM 0x29fdc** (archivo 0x2a512) llega a
`call 0x72f0` en 0x29ffe. En 0x2a086 / 0x2a08a se compara a0 con 0 y 1.
Los saltos 0x2a092 → 0x2a174 y 0x2a174 → 0x2b948 separan las alternativas.
🟡 Es el candidato a handler WIFI_DATA_CALC_REQ dentro de 0x29daa.
El ISS da un límite inferior incoherente para 0x29faa. El ID exacto del
mensaje y la identidad de a0 como beacon_type quedan abiertos.

| Camino PM | Entrada PM (archivo) | Segunda llamada PM | Extensiones PM (archivo) de 0x73200000 |
|---|---|---|---|
| a0=0, call 0x2a104 | 0xde06 (0xdfc8) | 0xde3a → 0xdcd2 (0xde9c) | 0xde20 (0xdfee), 0xdd08 (0xdec6) |
| a0=1, call 0x2a1e6 | 0xe39e (0xe570) | 0xe3ce → 0xdf46 (0xe108) | 0xe3b6 (0xe598), 0xdf74 (0xe13a) |

✅ Las cuatro llamadas incluyen `SC.mov g5,r0` en paralelo. En 0xde16 y
0xe3b0 se ve `SC.mov r0,g5`. En las dos rutas se conserva un argumento
que llega por **r0**. Las cuatro extensiones son `F807 3200`, H=0x73200.
Con F3B4 y L=000F / 000D / 0004, la fórmula de §3 da la misma dirección
0x73200000. Ninguna de esas cuatro combinaciones da 0x73278000.

🟡 Separar ese argumento de la base materializada localmente. Si los cinco bits
bajos de L codifican registros como en SC.mov, los candidatos son g7 en
0xde20 y 0xe3b6, g5 en 0xdd08 y r4 en 0xdf74. Control independiente para
el índice 13 en 0x21a80, 0x21ae6 y 0x21b4c, cada uno seguido de mov g5,r0.
El ISS X1622 no valida la semántica de esas cargas. XC323 también deja
undef o interpreta LS1 de forma incompatible con las DM de los literales.

❌ No hay fundamento para identificar r0 como IQ ni para confundir la
referencia compartida con una lectura de dos cadenas. En 0xdf54 / 0xdf9e
se referencian DM 0x4750 / 0x4754, junto a `RID-` en DM 0x475c (archivo
0x2f81c). 🟡 Podría tratarse de preparación de datos de beacon. No consta
la dirección del flujo, el formato de muestra, el paso ni la longitud del anillo.

## 5. Selección preliminar con X1622 (superada por §7)

✅ La rutina PM 0x1f434 (ret 0x20fd6) contiene call 0x16848 en 0x20d5c
(pico PRSCH) y después el bloque siguiente. No se presume que se ejecute
siempre, pues 0x20e22 puede saltar a 0x20f24.

| PM | Archivo | Evidencia TRACE32 X1622 |
|---|---|---|
| 0x20e3c | 0x21252 | SQ.bkrep #0x2,0x20ee4 |
| 0x20e52 | 0x2127c | SC.mov g6,r0 |
| 0x20e74 / 0x20ec6 | 0x2129a / 0x212e8 | Dos SQ.call{ds4,t} a 0x130c6 |
| 0x20edc | 0x212f2 | A.S.inc a14,a14 en paralelo con SC.adds r0,r6,r0 |
| 0x20ee2 / 0x20ee8 | 0x2130c / 0x21306 | El ISS imprime dos LS1.ld{8w} con r7 / r5, interpretación parcial |

✅ Las tres rutinas PM 0x12840, 0x130c6 y 0x134ba (archivos 0x12aae,
0x13348 y 0x13734) contienen diagnósticos IFFT en 0x12b96, 0x131be
y 0x136de. Sus retornos son 0x130c4, 0x134b8 y 0x137c6. En la tercera
se confirma call 0x23244 en 0x13768. En la segunda hay dos secuencias
compatibles con esa misma llamada (extensión en 0x13246 y 0x13272,
opcode DB6C 913F). No se cuentan como llamadas verificadas por el ISS.

🟡 **Candidato de análisis para MRC** en PM **0x20e3c**, inicio del bucle
con las dos llamadas. Es una frontera para seguir datos, sin validación como
punto de parche. Ni el contador ni las dos llamadas demuestran diversidad.
La dirección final 0x20ee4 cae dentro de la fila del ISS en 0x20ee2.
Se requiere resolver los límites VLIW y demostrar dos fuentes IQ, pesos,
suma compleja y destino común. No se ha enlazado este bloque con la RAM
del §4. ❌ Los picos MAC o el diagnóstico ss_ind aislados no bastan.

## 6. Reproducción offline

✅ `python -I -B framework/sdr/dsp_re/rx_map.py` comprueba el hash, reconstruye
PM y el mapa de páginas DM, y contrasta 17 direcciones con los patrones de §3
y §4. Con `--trace` reutiliza OracleT32 en SIM. Resultado local de ambos modos
exit 0, 14 comprobaciones del listado y 15095 filas undef de 41826.
Control negativo `--bin docs/temas/DSP_RX_DISASM.md` rechazado por hash (exit 2).
No se exportan binarios ni listados al árbol versionado.
🟡 El control reproduce la lectura estática de esta imagen. No prueba semántica,
ejecución del DSP ni contigüidad de muestras.

## 7. Corrección de perfil y límites VLIW

✅ Con `asm_oracle.OracleT32(cpu="CEVA-XC4500", loadaddr=0)` la misma PM
produce **27 undef en 31811 filas**. Para X1622 son 15095 en 41826 y para
XC323 son 12699 en 40665. En la muestra [0xdcd2,0xdfa0), XC4500 resuelve
109 de 109 filas. La selección se valida por las direcciones exactas de DM,
el ajuste de los prólogos y los finales de bucle. No identifica el silicio.
`rx_map.py --trace` actualizado, 39 comprobaciones correctas.

✅ Confirma en §3 los literales en r0, call 0x273a8 desde **0x27a06**
en RS_Gen y calls 0x23244 desde **0x13244 y 0x13270**. El bucle de §5
es **0x20e34** (archivo 0x2125a), `SC.mov #0x731e3c14,s2 || SQ.bkrep #2,0x20edc`.
El cuerpo incluye `mov g6,r0` dentro del bundle 0x20e42 y termina en
0x20edc con incremento de a14 y ajuste de pila. 0x20ee2 y 0x20ee8
son sumas de 0x4004 a s3 y s2, no lecturas de r7 y r5.

✅ **MSG_L1_DSP_WIFI_DATA_CALC_REQ = 0xc453** por las comparaciones
a9 < 0xc453 (0x29faa) y a9 > 0xc453 (0x29fb6), que desvían ambos casos
en 0x29fbe y 0x29fc6. En 0x29fc6 se carga DM 0x4b6c en r3. A igualdad
se entra en 0x29fdc. El registro r1 recibe el puntero M desde [g0−0xd0].
En 0x29ff0 se forma **g5 = M + 0x20**. Por tanto r0 pasado a 0xde06 y
0xe39e es el cuerpo del mensaje. ❌ No es la base IQ. La dirección independiente
0x73200000 se carga en g7 en 0xde1c / 0xe3b2, g5 en 0xdd08 y r4 en 0xdf74.
Quedan superadas las dudas de decodificación de §4.

## 8. Contrato IPC y bucle de sincronización con XC4500

✅ Sea P = M + 0x20. Las ramas 0x2a104 y 0x2a1e6 pasan P por r0.
En 0x29fe8–0x2a01a se preparan P+0x14 (longitud u16), P+8 y P+0xc
(dos campos de 32 bits del log), P+0x16 (tipo u8). 0x2a080 lee el tipo.
Se confirma la copia por bytes en 0x11ee8–0x11f26, con fuente r1 y destino r0.

| Tipo | PM | Longitud a0 | Fuente r1 | Destino r0 de call 0x11cb0 |
|---|---|---|---|---|
| 0 | 0xde06–0xde36 | u16[P+0x14] | P+0x18 | g7+0x126 = 0x73200126 |
| 1 | 0xe3ac–0xe3ca | u16[P+0x14] | P+0x18 | g7+0x14 = 0x73200014 |

✅ Ambos leen también g6 = u32[P+0x10] (0xde44–0xde4a y 0xe3d8–0xe3de).
Usan g6 en la llamada a 0x11f30 con a0=0 y a1=0x124f8, y como r1 en
0xdaba o 0xe1c6. Los dos caminos preparan 0xc454 al llamar a 0x6c5e.
Hay escrituras de bytes en 0xdd94 y 0xdf94. ❌ No son dos entradas IQ.
Son destinos alternativos del payload. Tampoco se ha verificado que g6 sea IQ.

✅ El camino hacia 0x20e34 viene del salto **0x1f6ac → 0x20e10** si
u32[g5+0x30] es cero. 0x20df4 salta a 0x20f3e. La ruta de pico PRSCH de
§5 no cae directamente en el bucle. Se compara [0x731d7c00] con [g0+0x24]
y se omite el bloque si coinciden. Con D=g7 del llamador, el mapa estático es:

| PM call → 0x130c6 | r0 de entrada | Primer argumento de pila [g0+8] del receptor |
|---|---|---|
| 0x20e74 | g6 = 0x1c680+0x4fac = 0x2162c | s2 inicial = 0x731e3c14 |
| 0x20ec6 | [D+0xa8] inicializado a 0x1c680+0x3ce8 = 0x20368 | s3 inicial = 0x731d7c08 |

✅ Evidencia en 0x1f5be–0x1f68a, 0x1f694–0x1f6ac y 0x20e2a–0x20edc.
r5 inicia en D+0x3c y r4 en D+0xa8. El postincremento −0x6c de 0x20e8a
lleva r4 a D+0x3c. Ambas llamadas leen r1, r2 y r3 de D+0x3c, +0x34 y +0x38
respectivamente. Las dos pasan a0=1, a1=a15, a2=a9, a3=a14, a4=0.
En 0x130d6–0x1315c, el receptor conserva r0 en s3, toma la zona de trabajo
en s2, borra su primera palabra de 32 bits y copia con destino s2+4.
0x131fc–0x13204 desplaza vectores en esa zona, con avance de 0x40 bytes.
0x13468 copia desde g6 del receptor al puntero de [g0+0x1c].

🟡 La diferencia entre zonas es 0xc00c = 3 × 0x4004. En 0x20ee2 y
0x20ee8 ambas avanzan 0x4004. El destino de bkrep es 0x20edc. No se
asume si los incrementos se repiten sin verificar la semántica de fin de bucle.
La separación de los dos r0 es 0x12c4. No se ha visto el intercalado +4/+8
del IQ capturado en `DSP_ISA_RE.md` §17. **0x20e34** es candidato para
inspección de dos entradas de sincronización, no un hook MRC validado.

## 9. Contraste con acumulaciones complejas

✅ En las 31811 filas XC4500 se observan ocho `VA.vmacx` con conjugación.
Se concentran en las entradas PM 0x17cea, 0x1815c, 0x183ae y 0x1898a.
La primera (archivo 0x17fe4) se llama en 0x1e952. El llamador prepara
r0/r1/r2/r3 desde un descriptor en 0x1e93a–0x1e942 y pasa como salida
la dirección local g0−0x34. Lee allí un escalar en 0x1e966.

✅ En 0x17e84–0x17e88 se selecciona entre los argumentos originales r2/r3.
0x17f46 carga dos vectores (r1 y r5, avance 0x40), 0x17f52 multiplica
con conjugación y 0x17f58 guarda en r4. El segundo bucle, **PM 0x17f9c**
(archivo 0x18292), carga desde r1=g6 y r4=s3 con avance 0x40. Estos
punteros proceden de la misma base g3, con g6=g3+a13 y s3=g3 en
0x17d42–0x17d4a. El MAC conjugado está en 0x17fe0 (archivo 0x182ee).
Hay comparación con 2 en 0x18028, reducción vectorial desde 0x1809c,
call 0x236fc en 0x180fa y store escalar en 0x1814e.

🟡 Compatible con una estimación por correlación. ❌ No prueba una salida
continua de IQ combinado. En BinComp el bucle 0x2367e contiene multiplicación
vectorial en 0x236a0, sin acreditar suma ponderada de dos antenas.
Se mantiene 0x20e34 como referencia de análisis de las dos IFFT, sin
contrato MRC confirmado. Pendiente identificar quién alimenta 0x2162c y
0x20368 y demostrar su relación con las cadenas físicas.
✅ `rx_map.py --trace` ampliado a 57 controles, todos correctos en SIM.

Para incluir el commit que contiene la propia tabla y los posteriores, usar
`git log --format="%h %s" -- docs/temas/DSP_RX_DISASM.md framework/sdr/dsp_re/rx_map.py`.

## Commits

| Hash | Asunto |
|---|---|
| 164bbae | docs(dsp): verifica la imagen y delimita las pruebas RX |
| cbc998b | docs(dsp): reconstruye PM y DM y corrige los vectores de entrada |
| 897b7fa | docs(dsp): localiza las referencias RX y el despacho de mensajes |
| 94c76d6 | docs(dsp): separa el argumento IPC de las cuatro referencias a RAM |
| c8347d6 | docs(dsp): identifica un bucle candidato con dos llamadas IFFT |
| c3106ea | feat(dsp): rx_map.py + mapa RX estatico (entradas PM, refs IQ, candidato MRC) |
| 7155c93 | fix(dsp): valida el perfil XC4500 y corrige los limites VLIW de RX |
| 3639f7f | docs(dsp): distingue el payload Wi-Fi de las dos entradas IFFT |

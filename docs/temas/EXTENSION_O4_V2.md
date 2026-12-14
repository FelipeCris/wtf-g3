# Extensión (parkeada): ¿se puede llevar el enlace O4 a las Goggles V2?

> **Idea de futuro de Felipe (2026-12-04), aparcada como extensión del proyecto.** No es trabajo
> activo ni parte de las Fases 1–5 de las G3. Es una **nota de factibilidad**, mayormente
> razonamiento de dominio + evidencia local ligera. Rigor: `✅` (evidencia/ruta) · `🟡`
> (hipótesis/dominio, sin verificar) · `❌` (descartado).
>
> **Aviso de alcance:** casi todo aquí es `🟡`. NO hemos reversado el subsistema de transmisión
> (ni de las G3 ni de las V2). Es un target distinto y mucho más grande que the third-party framework.

## 0. La pregunta
Si entendiéramos cómo las Goggles 3 se enlazan con las unidades aéreas **O4**, ¿podríamos trasladar
esa funcionalidad a unas **DJI FPV Goggles V2** (declaradas obsoletas)?

## 1. Qué dice la evidencia local `✅` (pero acotada)
El dump que tenemos es la capa **Android/Linux (the third-party framework)** de las G3. Un `grep` del árbol de the third-party framework por
`ocusync|o3|o4|air-unit|baseband|rf|…` **no revela el enlace digital O4**: solo aparece el path
**analógico** (`lib/plugins/analog-video/`, `libexec/the third-party framework-analog-host`) y plumbing propio de the third-party framework
(`run/bulk-routing.json`, `duss-routing-overlay.json`); el resto son falsos positivos (nombres de
fuentes `ARDU_*`). ⇒ `✅` **el enlace digital O4 NO vive en la capa que reversamos**: lo maneja el
**firmware stock de DJI / un SoC de banda base aparte**. Reversarlo sería otro proyecto (DSP/RF),
no una continuación de la RE de the third-party framework.

`✅` **Primera pista concreta del subsistema RF (del RE de analog-video):** el `libanalog_loader.so`
sube firmware a un **SoC módem** en `/vendor/modem_firmware/sparrow2/za530_pro/` (`ap/cp/dsp/l1c/scp.img`,
`/dev/.pigeon_bringup_done` → codename "pigeon"). Es el módem del path **analógico**; falta confirmar
🟡 si el enlace **digital O4** usa el mismo SoC u otro. Pero ya sabemos **dónde empezar a mirar** y que el
firmware del módem vive en `/vendor` (fuera del dump de the third-party framework). Ver `RE_PLUGIN_ANALOG_VIDEO.md`.

## 2. El principio: la compatibilidad la decide la *generación de radio*, no el "modelo" `🟡`
"Generación de gafas" (V2 / Integra / Goggles 2 / G3) es una frontera de **producto**. Quién-habla-con
-quién lo decide la **tecnología de transmisión del silicio** (baseband + front-end RF). Varias gafas
de distinta generación de producto pueden compartir la misma generación de radio y por eso
interoperar con la misma unidad aérea.

Ejemplo que lo ilustra (observación de Felipe): la unidad **O3** abarca varias generaciones de gafas
(V2, Integra, G3) porque todas llevan un radio capaz de O3/OcuSync-3, y DJI lo habilita por firmware.

## 3. El matiz decisivo: dirección de la compatibilidad `🟡`
- **Hacia atrás** (gafa **nueva** ← unidad **vieja**), p. ej. **O3 → G3**: fácil y común. El silicio
  nuevo implementa protocolos viejos (suele ser superset). Esto es lo que vemos con O3.
- **Hacia adelante** (gafa **vieja** ← unidad **nueva**), p. ej. **O4 → V2**: difícil/normalmente
  imposible. El silicio viejo no se diseñó para una generación de radio que no existía cuando se fabricó.

⇒ **Que O3 llegue a las G3 NO implica que O4 llegue a las V2** — son direcciones opuestas. Patrón:
*una unidad aérea alcanza las gafas cuyo radio es ≥ su generación de transmisión.* O3 ≤ (V2, Integra,
G3); O4 **>** V2 (casi seguro).

## 4. Software vs hardware `🟡`
- Dentro de una misma generación de radio: el cruce suele ser **habilitación por firmware** (DJI lo
  segmenta; potencialmente desbloqueable).
- Hacia arriba entre generaciones (hw viejo, tx nueva): **techo de hardware**, ningún firmware lo cura.
- Única vía para O4→V2: que el baseband de las V2 fuese *de facto* O4-capaz y DJI solo lo bloquease por
  software (**poco probable**). Y aun con la radio resuelta, faltaría que **códec / resolución / latencia
  / panel** de las V2 aguanten lo que O4 emite.

**Conclusión provisional `🟡`:** lo más probable es que la barrera O4→V2 sea **hardware** (generación de
radio), no un simple lockout. El port completo es improbable; lo honesto y alcanzable es **diagnosticar**
si la brecha es hw o sw.

## 5. Plan de diagnóstico (si algún día se retoma)
1. Identificar el **chip/firmware de transmisión** de las G3 (qué SoC de banda base, qué expone, dónde
   vive su firmware) — target nuevo, fuera del dump de the third-party framework.
2. Identificar el equivalente en las **V2**.
3. Determinar la **generación de transmisión** que soporta el silicio de cada una (O3-class vs O4-class).
4. Comparar el resto del pipeline (códec de vídeo, resolución/fps, panel, latencia).
5. **Dictamen:** ¿brecha de hardware (→ port imposible) o de firmware/lockout (→ quizá)?

## 6. Notas
- Legítimo: son equipos propios; interoperabilidad/reparación de un aparato obsoleto.
- Esfuerzo: **grande**, y de naturaleza distinta (RF/baseband/DSP), no una continuación de la RE de the third-party framework.
- Mi conocimiento de los modelos DJI tiene fecha de corte; las matrices de compatibilidad exactas
  cambian con firmware. El valor de esta nota es el **principio**, no afirmar una matriz concreta.

# Backlog de RE — qué falta reversar y dónde concentrar esfuerzo

> **Creado 2026-12-09.** Inventario para que Felipe ejecute la RE por su cuenta. **Nadie ha corrido RE
> nueva aquí**; esto solo lista brechas. Fuente: `THIRD-PARTY_INDEPENDENCIA_MAPA.md §4` + lo hallado al integrar
> `framework/vendor/opendji/findings/`.

## Reframe importante (leer primero)
Para el objetivo **"plugin de video analógico propio en gafa stock", la RE pesada YA ESTÁ HECHA** — pero
no por nosotros reversando a the third-party framework, sino por **OpenDJI, live-verificada en nuestra G3 (`e3t_zv902` 1400)**
(ver `framework/vendor/opendji/findings/sdr/`). El "GAP del bringup del módem" que figuraba en el mapa B7
era sobre **la vía de the third-party framework**; la **vía independiente de OpenDJI** (die `brload` + hook AP `s2_ap_hook` +
RXDFE) ya existe y funciona, y su código está en `framework/sdr/`. ⇒ **ahí lo que falta es integración +
reproducción en HW, NO RE.**

## Lo que YA está reversado — NO gastes esfuerzo aquí
- **Analógico RX completo (Sparrow2, G3):** BootROM/`brload`, consola LK, descifrado de los 6 firmwares
  (`ap/cp/dsp/l1c/scp/bootarea`), hook AP Cortex-M7, motor RXDFE de I/Q, Band 4 (48 canales FPV), recepción
  5.8 GHz NTSC live, streaming 25 MB/s. → `framework/vendor/opendji/findings/sdr/` + `framework/sdr/`.
- **the third-party framework:** boot-hook `ro.boot.json`/`self_lib`, preload shim, `pluginloaderd`/IPC NDJSON, gate ABI (no ata),
  `goggles-ui`/menú (API + hooks EW), `font-engine`, instalador sellado (a nivel de flujo), watchdog ADB.
  → `docs/temas/RE_*.md`.

## GAPs de RE reales que quedan — priorizados

| # | GAP | Dónde mirar | ¿Necesario para el analógico? | Dificultad |
|---|---|---|---|---|
| G1 | **Items "Untested" del analógico (perf/robustez):** streaming async con `USBDEVFS_SUBMITURB` pipelined (`cmd=13`), override manual de ganancia RX (`g_link_ctx +0x11..+0x18`), validación `cmd-addr` en módulos `SDRH` sin firmar | `framework/sdr/s2_ap_hook.c` + tablas L1C; `findings/sdr/rxdfe-and-iq-streaming.md §Untested` | **No** (el sync 25 MB/s ya basta para FPV 8 MHz) | Media (requiere HW Sparrow2) |
| G2 | **Geometría de vídeo exacta + pegamento I/Q→demod→VOP** (no es RE pura, es integración) | `framework/sdr/s2_sdr_daemon.c`, `fm_cvbs_demod.c`, `dji_vop_display.c` | **Sí**, pero es **integración/HW**, no RE | Media |
| G3 | **`bulk` routing overlay** (`duss-routing-overlay.json` 209KB / `bulk-routing.json` 213KB) + lógica de `pluginloader-bulk` como *service* | dump the third-party framework `share/core/components/bulk/`, binario `pluginloader-bulk` | **No — DESCARTADO** (herramienta libre; no manejamos desde PC; DUSS directo si hiciera falta) | Media |
| G4 | **TEE / instalador sellado `VARTD001`** (`/dev/tee0`, AES+CMAC) = **P3.1** | `the third-party framework-sealed-installer`, `/dev/tee0`, `RE_INSTALADOR_SELLADO.md` | **No — DESCARTADO** (es el DRM de the third-party framework; nuestra herramienta es libre, instalación sin cifrar) | **Alta** (TEE/TA; puede ser inviable sin romper cripto de HW) |
| G5 | **Unlock cripto de the third-party framework** (`the third-party framework-security` Ed25519 + `authorization.pub`) + flag "par privilegiado" (`client+0x64`) de `pluginloaderd` | `the third-party framework-security`, `RE_PLUGINLOADERD_DISPATCHER.md §10` | **No** (solo para RPCs privilegiados online del framework de the third-party framework) | Alta |
| G6 | **Menores:** override de init (`/vendor/etc/init`, no capturado), *folding* glifo-a-glifo del atlas `font-engine`, set de mensajes de `analog-control.sock` | `RE_PRELOAD_SHIM_INYECCION.md §5`, `RE_PLUGIN_FONT_ENGINE.md §7` | **No** (el `self_lib` evita el init override; usamos nuestro propio IPC) | Baja-media |

## Dónde concentrar TU esfuerzo (recomendación honesta)
1. **Si tu meta es el plugin analógico:** **casi no hay RE que hacer.** Enfócate en **HW/integración** —
   reproducir en la 2ª G3 el bringup (`s2_ap_bringup.py`) → captura I/Q (RXDFE) → `fm_cvbs_demod` → salida por
   el plano VOP (`dji_vop_display`), y empaquetar como mod. Primer paso: la guía de HW del loader
   (`OPENDJI_FRENTE3_GUIA_HW_GUIADA.md`); luego el analógico con el mismo patrón.
2. **Si quieres independencia TOTAL del framework de the third-party framework:** el GAP de más valor es **G3 (bulk routing)**,
   y solo si quieres canal de control DUML. **G4 (TEE)** solo si necesitas instalación sellada/portable —
   y es el más caro (posiblemente inviable).
3. **Evitables por diseño:** G5 y G6 (elegimos caminos más simples: `self_lib` + IPC propio + Vía B).

## En una frase
Lo analógico no está frenado por falta de RE (OpenDJI ya la hizo y verificó en G3): está a **una
reproducción en HW + integración + empaquetado** de distancia. La RE que queda (G3–G6) es **opcional** para
el framework completo, no para el video analógico.

> **Decisión (2026-12-09):** G3 (`bulk` routing) y G4 (TEE/instalación sellada) quedan **descartados**: nuestra herramienta es **libre**, no queremos control-desde-PC ni instalación cifrada/atada al equipo como the third-party framework. La vía de instalación es la directa (`g3_boot_json_install.py`: adb + Permissive, sin TEE).

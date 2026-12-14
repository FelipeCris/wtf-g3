# PROVENANCE — `framework/vendor/opendji/`

Código y documentación MIT reutilizados de **OpenDJI** (`https://github.com/LAP87/OpenDJI.git`),
upstream `main` @ `c140dbf24e30af73329390961a078cb39a349c94`. Se conserva `LICENSE` (MIT). Traído el
2026-12-09 ("integrar lo útil de OpenDJI"). El repo se prepara como público: nada de secretos aquí.

## Qué se trajo y por qué

| Pieza | Qué es | Por qué nos sirve |
|---|---|---|
| `duml/` | **Librería Python del protocolo DUML** (client/frame/payload/transport/cli + tests) | Es un **cliente estructurado** del protocolo; nosotros solo teníamos scripts sueltos de *parsing* de capturas (`REA-QWEN/scripts/dumlv1_parser.py`, `extract_*`). Complementa (live client vs. análisis offline). `py_compile` OK, `import duml.*` OK. |
| `safe-restore/safe_restore.py` | Backup/restore **verificado** de particiones G3 por adb (gates G1–G7, `selftest` offline) | **Red de seguridad para la prueba en HW del loader** (backup antes, restore si algo falla). `selftest` OK. |
| `safe-restore/rescue_die.py` | Rescate del die **Sparrow2** (N3) por gpio→BootROM→brload | N3, pero **documenta el bringup del die Sparrow2** (referencia directa para el analógico G3). |
| `findings/sdr/*` | RE **live-verificada en G3 `e3t_zv902` 1400** de la cadena analógica: Sparrow2 BootROM/brload, consola LK, descifrado de los 6 firmwares, hook AP `s2_ap_hook`, motor **RXDFE** de I/Q, Band 4, recepción 5.8 GHz NTSC, streaming 25 MB/s | **Cierra el supuesto GAP del bringup del módem**: OpenDJI ya lo reversó y verificó en nuestro hardware. Es el conocimiento que faltaba para nuestro plugin analógico. |
| `findings/mods-and-ui/ecosystem-comparison.md` | Comparativa de ecosistemas | Contexto. |

## Qué se EXCLUYÓ a propósito (y por qué)
- `tools/duml/exp_blackbox_rce.py`, `tools/duml/perma_root_fast.py` — **exploits de RCE / root**: fuera de
  alcance y no deben ir a un repo público. No se traen.
- `tools/root/*` (`adb_enable`, `n3_auto_root.sh`, `n3_root_probe.sh`, `vendor_push.py`) — rooteo, parte N3; ya
  tenemos root por toolya.
- `findings/sdr/assets/*.png` — previews, no esenciales (se omiten para mantener el repo ligero).
- Resto de `findings/` de **N3** (`zv300-*`, `n3-*`) — no cubrimos N3.

## Relación con nuestro código
El código analógico ejecutable ya vive en `framework/sdr/` (incluye `s2_ap_hook.c`, `s2_ap_bringup.py`,
`s2_sdr_daemon.c`, `s2_usb3_ctl.c`, `die-usb/die_probe.c`, `sparrow2_lk_dump.py`, `fm_cvbs_demod.c`,
`dji_vop_display.c`); estas `findings/` son el **mapa de RE** que lo explica. Ver `docs/temas/RE_BACKLOG_GAPS.md`.

# DJI Goggles 3 Deep Dive

**Reverse engineering of the DJI Goggles 3 (`e3t_zv902`) — analog FPV video, the Sparrow2
modem/DSP, firmware, and the on-device modding stack.** This is the full working repository:
original tooling, measurements, reverse-engineering notes and a modding framework built while
figuring out how to get **analog video** out of the Goggles 3.

> Part of the **WTF-G3** project. Source: **visualRea / FelipeCris**. Licensed **MIT** (see
> [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE)).

Keywords: DJI Goggles 3, DJI Goggles reverse engineering, analog FPV, CVBS, FM demodulation,
Sparrow2 modem, CEVA DSP, firmware matrix, SDR, DJI firmware, G3 mod, watchdog, ADB.

---

## ⚠️ Read before you touch hardware

Parts of this repo describe and automate **low-level firmware operations on the Sparrow2 modem**,
including loading **DSP firmware that is not signed by DJI** by defeating the bootloader signature
check (`framework/sdr/dsp_re/`, the `*bringup*` scripts). The TBIE key lives in OTP and nobody has
it: **do not touch OTP and do not reflash the TBIE-wrapped images — that bricks the goggles.** The
techniques here were developed and tested on hardware we own. If you run any of it, you do so at
your **own risk**. Nothing here is a product; there is no warranty (see `LICENSE`).

## What's inside

| Path | What |
|---|---|
| `framework/sdr/` | The core: CEVA Sparrow2 DSP reverse engineering (disassembler tables, image forge/bypass pipeline), FM→CVBS demodulator with a synthetic PAL/NTSC test harness, MRC diversity, the AP hook, IQ/RXDFE taps, and the modem bring-up tooling. |
| `framework/mods/` | On-device modding framework (plugin loader, menu injection, compositor, install/boot hooks). |
| `framework/vendor/opendji/` | Vendored **OpenDJI** (MIT, © LAP87) — DUML client, safe backup/restore, and live-verified Sparrow2 analog findings. See its `PROVENANCE.md`. |
| `framework/install/` | Installer/loader bundles and hardware test harness. |
| `scripts/` | Firmware-matrix tooling (`sparrow2_imh_inspect.py`, manifest), Ghidra headless harnesses, MP4/HEVC analysis, local-model (Qwen) serving. |
| `capture-kit/` | ADB/capture/frida/mitm tooling used to observe the device. |
| `REA-QWEN/` | Reverse-engineering analysis artifacts and parsers. |
| `docs/` | The deep dive: methods, findings, the firmware profile matrix, watchdog/ADB persistence, problems-and-solutions, and session history. Start at [`docs/INDEX.md`](docs/INDEX.md). |

### Quick start (no hardware needed)

```sh
# Validate the firmware-header parser without any firmware:
python scripts/sparrow2_imh_inspect.py --selftest

# Build & run the FM->CVBS measurement harness (synthetic vectors):
cc -O2 -o test_fm_cvbs framework/sdr/test_fm_cvbs.c framework/sdr/fm_cvbs_demod.c
./test_fm_cvbs
```

To fingerprint a profile or tap live IQ you need a dump of **your own** Goggles 3; see
[`docs/observation-methods.md`](docs/observation-methods.md).

## Provenance & scope

- **Original work.** The code, measurements and documentation here are our own, from reverse
  engineering DJI **stock** firmware on hardware we own, plus host-side synthetic measurements.
- **No DJI firmware is redistributed** — only header checksums, SHA-256 hashes and metadata. The
  DJI modem images are encrypted (TBIE) and are not included.
- **A paid third-party G3 modding framework exists**, and some of what we learned (e.g. the analog
  sample-frame layout, parts of the pipeline) was derived by **observing that framework running on
  our own device**. **None of that framework's files, binaries, source or packaged artifacts are
  redistributed here**, and its product name has been removed; it is referred to only as "the
  third-party framework." Our in-depth teardowns *of that product* are deliberately **not** in this
  repository.
- **Upstream lineage.** `framework/vendor/opendji/` is MIT-licensed OpenDJI (© LAP87), kept with its
  `LICENSE` and `PROVENANCE.md`.

## License

**MIT** — see [`LICENSE`](LICENSE). The repository is MIT throughout; the vendored OpenDJI code is
also MIT (© LAP87). Contributions donated into [TinkerGlass](https://github.com/tinkerglass-org/tinkerglass)
are governed by their AGPL-3.0 in their tree; this copy stays MIT.

If you reuse this, please keep a reference to **visualRea / FelipeCris**.

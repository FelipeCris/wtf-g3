# DJI Goggles 3 Deep Dive

**Reverse engineering of the DJI Goggles 3 (`e3t_zv902`) analog FPV video path** — the
Sparrow2 modem/DSP firmware, FM→CVBS demodulation, and the firmware profile matrix.
Original tooling, measurements and documentation for building an **analog video receiver**
on the Goggles 3, released as an open contribution.

> Part of the **WTF-G3** project. Source: **visualRea / FelipeCris**. Licensed **MIT** (see
> [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE)).

Keywords: DJI Goggles 3, DJI Goggles reverse engineering, analog FPV, CVBS, FM demodulation,
Sparrow2 modem, firmware matrix, SDR, DJI firmware, G3 mod.

---

## Why this exists

The Goggles 3 can receive **analog FPV** if you drive the Sparrow2 radio and demodulate its
output. This repo publishes the **replicable methods** and **our tooling** so anyone with a
Goggles 3 can reproduce the observations on **their own device** — turning "we observed X" into
"run this and you'll see X." It is offered as a contribution to the open-source
[TinkerGlass](https://github.com/tinkerglass-org/tinkerglass) effort (analog FPV mod) and to
anyone doing G3 research.

**No firmware is redistributed here** — only header checksums, SHA-256 hashes, metadata, code
and methods. See *Provenance* below.

## What's inside

### `docs/` — methods and findings
| Doc | Topic |
|---|---|
| [`docs/issue-99-profile-map.md`](docs/issue-99-profile-map.md) | Firmware **profile map**: `pigeon_current_type` ↔ paired drone ↔ Sparrow2 modem profile; what `omc_init` is (`za530_pro = 0xa625`); per-profile fingerprints (`cksum_plain` + SHA-256); how to generalize a multi-profile firmware matrix. |
| [`docs/issue-170-fm-cvbs-measurement.md`](docs/issue-170-fm-cvbs-measurement.md) | **FM→CVBS measurement** method: PSNR/NCC, hsync/field lock, FM discriminator accuracy, synthetic NTSC/PAL test vectors, and a PAL/NTSC + multi-TX test plan. |
| [`docs/observation-methods.md`](docs/observation-methods.md) | **Replicable procedures** (M1 profile ID, M2 USB capture, M3 sample format, M4 IQ/MRC tap, M5 FM→CVBS measurement) pointing at the exact script that regenerates each observation on your own G3. |

### `scripts/` — firmware matrix
- [`scripts/sparrow2_imh_inspect.py`](scripts/sparrow2_imh_inspect.py) — decode the `IM*H`/`SDRH`
  modem image header (type, version, date, load addresses, `cksum_plain`, section table, entropy
  profile) to **identify the loaded profile without decryption**. Has `--selftest`.
- [`scripts/sparrow2_fw_manifest.json`](scripts/sparrow2_fw_manifest.json) — reference manifest:
  55 stock images (11 profiles × 5 `.img`) with `cksum_plain`, `date_bcd`, `size`, `sha256`
  (**metadata/hashes only, no firmware bytes**).

### `framework/sdr/` — demod + transport (C, freestanding/host)
- `fm_cvbs_demod.{c,h}` — CVBS decoder (H/V sync, luma, **PAL/NTSC chroma** with V-sign /
  line-switch / color-killer fixes) + FM discriminator.
- `s2_fm_atan2_lut6.h` + `gen_fm_lut6.py` — integer `atan2` FM discriminator via LUT (no float,
  ±1 LSB, ~96% exact) and its generator.
- `test_fm_cvbs.c`, `test_fm_synth.h`, `fms1_cvbs_offline.c` — **synthetic** NTSC/PAL test harness
  with PSNR/NCC/hsync/color metrics and an offline driver.
- `s2_usb_stream.{c,h}`, `s2_ring.h`, `test_s2_usb_stream.c` — asynchronous usbfs
  (`SUBMITURB`/`REAPURB`) reader + lossless SPSC ring, for streaming modem samples to the AP.

## Quick start

```sh
# 1) Validate the firmware-header parser without any firmware:
python scripts/sparrow2_imh_inspect.py --selftest

# 2) Build & run the FM->CVBS measurement harness (synthetic vectors):
cc -O2 -o test_fm_cvbs framework/sdr/test_fm_cvbs.c framework/sdr/fm_cvbs_demod.c
./test_fm_cvbs

# 3) Build & run the USB stream / ring self-test:
cc -O2 -o test_s2_usb_stream framework/sdr/test_s2_usb_stream.c framework/sdr/s2_usb_stream.c
./test_s2_usb_stream
```

To fingerprint a profile you need a dump of **your own** Goggles 3 modem images
(`ap/dsp/l1c/cp/rxdfe.img`); see `docs/observation-methods.md` (M1).

## Provenance (clean-room)

- All code and data here is **original work** by visualRea / FelipeCris, from our own reverse
  engineering of DJI **stock** firmware (we own the device) and our own **host-side synthetic
  measurements**.
- **No firmware bytes/images/dumps** are included — only header checksums, SHA-256 hashes and
  metadata. DJI modem images are encrypted (TBIE) and are not redistributed.
- **Nothing here is derived from any paid third-party modding framework.** A few items that
  depend on observing third-party traffic or on external lineage (e.g. the sample-frame layout,
  the OpenDJI-lineage MRC) are **not** in this first release; they are described as methods you
  can re-derive on your own device, and are available on request pending provenance review.

## License

**MIT** — see [`LICENSE`](LICENSE). Contributions incorporated into TinkerGlass are a donation:
the copy in their tree is governed by their AGPL-3.0 license; this copy stays MIT.

If you reuse this, please keep a reference to **visualRea / FelipeCris**.

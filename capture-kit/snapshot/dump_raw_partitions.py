#!/usr/bin/env python3
"""
dump_raw_partitions.py — Volcado raw solo lectura de particiones eMMC del DJI Goggles 3.

Vuelca las 24 particiones de /dev/block/by-name/* más mmcblk0boot0 y mmcblk0boot1
(excluyendo explícitamente la microSD /dev/block/mmcblk1* y /mnt/media_rw/sdcard0).

Propósito:
  Complementar snapshot.py recuperando offline (sin modificar el dispositivo ni SELinux):
  - /mnt/media_rw/emulated (partición `media`, exFAT en claro)
  - Archivos con Permission denied bajo SELinux en /system, /data, /cache, /blackbox/upgrade, /blackbox
  - Slot inactivo (A) y particiones de arranque/calibración raw (gpt, env, factory_raw, cali_raw*, normal*, scp*, tos*)

Uso:
  python dump_raw_partitions.py --out D:\\repo\\G3\\snapshots\\baseline-20261124\\raw_partitions
  python dump_raw_partitions.py --out <dir> --adb <path> [--serial S] [--partitions media,system_2,userdata]
"""
import argparse
import hashlib
import json
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

DEFAULT_ADB = r"<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe"

# Todas las 26 particiones de la eMMC (mmcblk0); nunca incluye mmcblk1 / sdcard0.
PARTITIONS = [
    ("mmcblk0boot0", "/dev/block/mmcblk0boot0"),
    ("mmcblk0boot1", "/dev/block/mmcblk0boot1"),
    ("gpt", "/dev/block/by-name/gpt"),
    ("env", "/dev/block/by-name/env"),
    ("panic", "/dev/block/by-name/panic"),
    ("factory", "/dev/block/by-name/factory"),
    ("cali", "/dev/block/by-name/cali"),
    ("meta_raw", "/dev/block/by-name/meta_raw"),
    ("factory_raw", "/dev/block/by-name/factory_raw"),
    ("cali_raw1", "/dev/block/by-name/cali_raw1"),
    ("cali_raw2", "/dev/block/by-name/cali_raw2"),
    ("scp", "/dev/block/by-name/scp"),
    ("scp_2", "/dev/block/by-name/scp_2"),
    ("tos", "/dev/block/by-name/tos"),
    ("tos_2", "/dev/block/by-name/tos_2"),
    ("normal", "/dev/block/by-name/normal"),
    ("normal_2", "/dev/block/by-name/normal_2"),
    ("media", "/dev/block/by-name/media"),
    ("cache", "/dev/block/by-name/cache"),
    ("userdata", "/dev/block/by-name/userdata"),
    ("upgrade", "/dev/block/by-name/upgrade"),
    ("system_2", "/dev/block/by-name/system_2"),
    ("vendor_2", "/dev/block/by-name/vendor_2"),
    ("vendor", "/dev/block/by-name/vendor"),
    ("system", "/dev/block/by-name/system"),
    ("blackbox", "/dev/block/by-name/blackbox"),
]


def adb_base(adb: str, serial: str | None) -> list[str]:
    args = [adb]
    if serial:
        args += ["-s", serial]
    return args


def adb_shell(adb: str, serial: str | None, cmd: str, timeout: int = 30) -> str:
    r = subprocess.run(adb_base(adb, serial) + ["shell", cmd], capture_output=True, text=True, timeout=timeout)
    return r.stdout.strip()


def get_expected_bytes(adb: str, serial: str | None, dev: str) -> int | None:
    out = adb_shell(adb, serial, f"blockdev --getsize64 {dev} 2>/dev/null || wc -c < {dev} 2>/dev/null")
    for tok in out.split():
        if tok.isdigit():
            return int(tok)
    return None


def detect_magic(img_path: Path) -> str:
    try:
        with open(img_path, "rb") as f:
            head = f.read(0x440)
        if len(head) >= 11 and head[3:11] == b"EXFAT   ":
            return "EXFAT"
        if len(head) >= 0x43A and head[0x438:0x43A] == b"\x53\xef":
            return "ext4"
        if head[:4] == b"IM*H":
            return "IM*H"
        if head[:4] == b"UNR0":
            return "UNR0"
        if len(head) >= 0x208 and head[0x200:0x208] == b"EFI PART":
            return "GPT"
        return head[:16].hex()
    except Exception as e:
        return f"err:{e}"


def sha256_file(p: Path, chunk: int = 1 << 20) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        while True:
            b = f.read(chunk)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def dump_one(adb: str, serial: str | None, out_dir: Path, name: str, dev: str, resume: bool = False) -> dict:
    if "mmcblk1" in dev or "sdcard" in dev:
        raise ValueError(f"Refusing to touch external SD device: {dev}")
    expected = get_expected_bytes(adb, serial, dev)
    dest = out_dir / f"{name}.img"

    if resume and dest.exists() and expected is not None and dest.stat().st_size == expected:
        magic = detect_magic(dest)
        digest = sha256_file(dest)
        print(
            f"[SKIP] {name:14} {expected:>13,} B (verified)        magic={magic:6} sha256={digest[:16]}...",
            flush=True,
        )
        return {
            "name": name,
            "device": dev,
            "file": f"{name}.img",
            "expected_bytes": expected,
            "actual_bytes": expected,
            "size_match": True,
            "rc": 0,
            "elapsed_sec": 0.0,
            "speed_mib_s": 0.0,
            "magic": magic,
            "sha256": digest,
            "resumed_existing": True,
            "stderr": "",
        }

    if dest.exists():
        dest.unlink()

    t0 = time.time()
    with open(dest, "wb") as f:
        proc = subprocess.run(
            adb_base(adb, serial) + ["exec-out", f"dd if={dev} bs=65536 2>/dev/null"],
            stdout=f,
            stderr=subprocess.PIPE,
            timeout=1800,
        )
    elapsed = round(time.time() - t0, 2)
    written = dest.stat().st_size if dest.exists() else 0
    magic = detect_magic(dest) if written > 0 else "empty"
    digest = sha256_file(dest) if written > 0 else ""
    size_ok = (expected is None and written > 0) or (expected == written)
    speed_mbs = round((written / (1024 * 1024)) / max(elapsed, 0.01), 2)
    status = "OK" if (proc.returncode == 0 and size_ok) else "MISMATCH_OR_ERR"
    print(
        f"[{status}] {name:14} {written:>13,} B (exp={expected}) "
        f"{elapsed:6.1f}s ({speed_mbs:5.1f} MiB/s) magic={magic:6} sha256={digest[:16]}...",
        flush=True,
    )
    return {
        "name": name,
        "device": dev,
        "file": f"{name}.img",
        "expected_bytes": expected,
        "actual_bytes": written,
        "size_match": size_ok,
        "rc": proc.returncode,
        "elapsed_sec": elapsed,
        "speed_mib_s": speed_mbs,
        "magic": magic,
        "sha256": digest,
        "resumed_existing": False,
        "stderr": (proc.stderr or b"").decode(errors="replace").strip(),
    }


def main():
    ap = argparse.ArgumentParser(description="Volcado raw solo lectura de particiones eMMC del DJI Goggles 3")
    ap.add_argument("--out", required=True, help="Carpeta de salida para las imágenes .img y raw_manifest.json")
    ap.add_argument("--adb", default=DEFAULT_ADB, help="Ruta a adb.exe")
    ap.add_argument("--serial", default=None, help="Serial ADB opcional")
    ap.add_argument("--resume", action="store_true", help="Reutiliza imágenes ya volcadas con tamaño exacto verificado")
    ap.add_argument(
        "--partitions",
        default=",".join(n for n, _ in PARTITIONS),
        help="Lista separada por comas de particiones a volcar",
    )
    args = ap.parse_args()

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    wanted = {x.strip() for x in args.partitions.split(",") if x.strip()}
    selected = [(n, d) for n, d in PARTITIONS if n in wanted]
    if not selected:
        print("No valid partitions selected.", file=sys.stderr)
        return 2

    started = datetime.now(timezone.utc).isoformat()
    serial = args.serial
    if not serial:
        r_ser = subprocess.run([args.adb, "get-serialno"], capture_output=True, text=True)
        serial = r_ser.stdout.strip() or "unknown"

    by_name = adb_shell(args.adb, args.serial, "ls -la /dev/block/by-name")
    (out_dir / "by-name.txt").write_text(by_name + "\n", encoding="utf-8")

    results = []
    total_bytes = 0
    failures = 0
    for name, dev in selected:
        res = dump_one(args.adb, args.serial, out_dir, name, dev, resume=args.resume)
        results.append(res)
        total_bytes += res["actual_bytes"]
        if not res["size_match"] or res["rc"] != 0:
            failures += 1

    manifest = {
        "device_serial": serial,
        "started_at_utc": started,
        "finished_at_utc": datetime.now(timezone.utc).isoformat(),
        "output_root": str(out_dir),
        "excluded_devices": ["/dev/block/mmcblk1", "/dev/block/mmcblk1p1", "/mnt/media_rw/sdcard0"],
        "total_partitions": len(results),
        "failures": failures,
        "total_bytes": total_bytes,
        "partitions": results,
    }
    (out_dir / "raw_manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(
        f"\n[DONE] {len(results)} partitions dumped, {total_bytes:,} B ({total_bytes/1024**3:.2f} GiB), failures={failures}",
        flush=True,
    )
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())

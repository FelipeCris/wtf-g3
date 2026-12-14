#!/usr/bin/env python3
"""
snapshot.py — Snapshot raíz de DJI Goggles 3 (espejo de "My Backup") (Fase C / D3)

Replica EXACTAMENTE la estructura del backup original para permitir diff directo:
  <out>/
    files/<mount>/...      -> archivos extraídos
    archives/<mount>.tar   -> tar lossless (perms, owners, symlinks)
    metadata/              -> device-info, getprop, partitions, processes, symlinks, file-index
    logs/<mount>.tar.stderr.log
    manifest.json          -> SHA-256 por archive + stats de extracción
    README.txt

Uso:
  python snapshot.py take --out D:\\repo\\G3\\snapshots\\baseline-20261124 --adb <path> [--serial S] [--mounts system,vendor,data,...]
  python snapshot.py list   --adb <path>

Los mounts por defecto son los del backup original.
"""
import argparse
import hashlib
import json
import re
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

DEFAULT_ADB = r"<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe"

MOUNTS = [
    ("factory_data", "/factory_data", []),
    ("cali", "/cali", []),
    ("cache", "/cache", []),
    ("data", "/data", []),
    ("vendor", "/vendor", []),
    ("blackbox_upgrade", "/blackbox/upgrade", []),
    ("system", "/system", []),
    ("blackbox", "/blackbox", ["upgrade"]),
]

WIN_ILLEGAL_PART = re.compile(r'[<>:"\\|?*\x00-\x1f]')


def adb_shell(adb, serial, cmd, timeout=600):
    args = [adb]
    if serial:
        args += ["-s", serial]
    args += ["shell", cmd]
    return subprocess.run(args, capture_output=True, text=False, timeout=timeout)


def adb_exec_out_to_file(adb, serial, cmd, dest_path: Path, timeout=3600):
    args = [adb]
    if serial:
        args += ["-s", serial]
    args += ["exec-out", cmd]
    with open(dest_path, "wb") as f:
        return subprocess.run(args, stdout=f, stderr=subprocess.PIPE, timeout=timeout)


def adb_pull(adb, serial, remote, local, timeout=1800):
    args = [adb]
    if serial:
        args += ["-s", serial]
    args += ["pull", remote, str(local)]
    return subprocess.run(args, capture_output=True, text=False, timeout=timeout)


def sha256_file(p: Path, chunk=1 << 20):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        while True:
            b = f.read(chunk)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def safe_part(n: str) -> str:
    return WIN_ILLEGAL_PART.sub("_", n)


def extract_tar(tar_path: Path, dest: Path):
    """Extrae manteniendo estructura; symlinks como .symlink y renombra partes ilegales para Windows."""
    import tarfile
    stats = {"files": 0, "dirs": 0, "symlinks": 0, "hardlinks": 0, "specials": 0,
             "extracted_bytes": 0, "renamed_for_windows": 0, "unpack_errors": 0}
    dest.mkdir(parents=True, exist_ok=True)
    with tarfile.open(tar_path, "r:") as tf:
        for m in tf.getmembers():
            raw_parts = [p for p in m.name.lstrip("./").split("/") if p and p != "."]
            if not raw_parts:
                continue
            safe_parts = []
            renamed = False
            for p in raw_parts:
                if p == "..":
                    continue
                if WIN_ILLEGAL_PART.search(p):
                    safe_parts.append(safe_part(p))
                    renamed = True
                else:
                    safe_parts.append(p)
            if not safe_parts:
                continue
            target = dest.joinpath(*safe_parts)
            try:
                if m.isdir():
                    target.mkdir(parents=True, exist_ok=True)
                    stats["dirs"] += 1
                elif m.issym():
                    linkfile = target.with_name(target.name + ".symlink")
                    linkfile.parent.mkdir(parents=True, exist_ok=True)
                    linkfile.write_text(m.linkname, encoding="utf-8")
                    stats["symlinks"] += 1
                elif m.isreg():
                    if renamed:
                        stats["renamed_for_windows"] += 1
                    target.parent.mkdir(parents=True, exist_ok=True)
                    fobj = tf.extractfile(m)
                    if fobj is None:
                        continue
                    with open(target, "wb") as out_f:
                        while True:
                            chunk = fobj.read(1 << 20)
                            if not chunk:
                                break
                            out_f.write(chunk)
                            stats["extracted_bytes"] += len(chunk)
                    stats["files"] += 1
                elif m.islnk():
                    stats["hardlinks"] += 1
                else:
                    stats["specials"] += 1
            except Exception as e:
                stats["unpack_errors"] += 1
                print(f"  [unpack-err] {m.name}: {e}", file=sys.stderr)
    return stats


def take_snapshot(out: Path, adb: str, serial: str | None, mounts: list[tuple[str, str, list[str]]]):
    out.mkdir(parents=True, exist_ok=True)
    (out / "archives").mkdir(exist_ok=True)
    (out / "files").mkdir(exist_ok=True)
    (out / "metadata").mkdir(exist_ok=True)
    (out / "logs").mkdir(exist_ok=True)

    started = datetime.now(timezone.utc).isoformat()
    manifest = {
        "device_serial": serial or "unknown",
        "started_at_utc": started,
        "output_root": str(out),
        "restricted_mounts": [],
        "mounts": [],
    }

    # device serial / info
    r = adb_shell(adb, serial, "getprop ro.serialno", timeout=30)
    if not serial and r.returncode == 0:
        cand = r.stdout.decode(errors="replace").strip()
        if cand:
            serial = cand
    if not serial:
        r_ser = subprocess.run([adb, "get-serialno"], capture_output=True, text=True, timeout=30)
        if r_ser.returncode == 0 and r_ser.stdout.strip():
            serial = r_ser.stdout.strip()
    manifest["device_serial"] = serial or "unknown"
    r2 = adb_shell(adb, serial, "getprop ro.product.model; getprop ro.product.device; getprop ro.build.fingerprint", timeout=30)
    (out / "metadata" / "device-info.txt").write_text(
        f"serial: {serial}\n" + r2.stdout.decode(errors="replace"), encoding="utf-8")

    # metadata globales
    cmds = {
        "getprop.txt": "getprop",
        "partitions.txt": "cat /proc/partitions; echo ---; df -h 2>/dev/null; echo ---; cat /proc/mounts",
        "processes.txt": "ps -A 2>/dev/null || ps aux",
    }
    for fname, cmd in cmds.items():
        rr = adb_shell(adb, serial, cmd, timeout=60)
        (out / "metadata" / fname).write_bytes(rr.stdout)

    # symlinks por mount (find -type l)
    symlinks_lines = []
    for name, remote, _excl in mounts:
        rr = adb_shell(adb, serial, f"find {remote} -type l 2>/dev/null", timeout=120)
        for line in rr.stdout.decode(errors="replace").splitlines():
            if line.strip():
                symlinks_lines.append(f"{name}\t{line.strip()}")
    (out / "metadata" / "symlinks.tsv").write_text("\n".join(symlinks_lines) + "\n", encoding="utf-8")

    file_index_lines = ["mount\tpath\tsize"]
    total_files = 0
    total_unpacked = 0

    for name, remote, excluded in mounts:
        print(f"[mount] {name} ({remote})", flush=True)
        archive_name = f"{name}.tar"
        archive_local = out / "archives" / archive_name
        unpack_dir = out / "files" / name
        err_remote = f"/data/local/tmp/.snap_err_{name}.log"
        err_local = out / "logs" / f"{name}.tar.stderr.log"

        # limpiar log de error remoto previo
        adb_shell(adb, serial, f"rm -f {err_remote} 2>/dev/null", timeout=30)

        # stream tar directo por adb exec-out (evita llenar /data en el dispositivo)
        eff_excluded = list(excluded)
        if remote == "/data":
            eff_excluded.append("local/tmp/.snap_err_data.log")
        excl_flags = " ".join(f"--exclude={e} --exclude=./{e}" for e in eff_excluded)
        if excl_flags:
            tar_cmd = f"tar -C {remote} {excl_flags} -cf - . 2>{err_remote}"
        else:
            tar_cmd = f"tar -C {remote} -cf - . 2>{err_remote}"

        t0 = time.time()
        rr_pull = adb_exec_out_to_file(adb, serial, tar_cmd, archive_local, timeout=3600)
        elapsed = time.time() - t0
        adb_rc = rr_pull.returncode

        # recuperar stderr del tar y limpiar remoto
        rr_err = adb_shell(adb, serial, f"cat {err_remote} 2>/dev/null; rm -f {err_remote} 2>/dev/null", timeout=60)
        stderr_data = rr_err.stdout or b""
        err_local.write_bytes(stderr_data)
        warnings = [l for l in stderr_data.decode(errors="replace").splitlines() if "Permission denied" in l or "denied" in l.lower()]

        if not archive_local.exists() or archive_local.stat().st_size == 0:
            print(f"  [FAIL] pull de {name}.tar falló (rc={adb_rc})", file=sys.stderr, flush=True)
            manifest["mounts"].append({
                "name": name, "remote": remote, "excluded": excluded, "failed": True,
                "pull": {"adb_rc": adb_rc, "tar_warning_count": len(warnings)},
            })
            continue

        # extraer
        t1 = time.time()
        stats = extract_tar(archive_local, unpack_dir)
        stats["unpack_sec"] = round(time.time() - t1, 3)

        # file-index
        for fp in unpack_dir.rglob("*"):
            if fp.is_file():
                file_index_lines.append(f"{name}\t{fp.relative_to(unpack_dir)}\t{fp.stat().st_size}")
                total_files += 1
        total_unpacked += stats["extracted_bytes"]

        ab = archive_local.stat().st_size
        manifest["mounts"].append({
            "name": name,
            "remote": remote,
            "excluded": excluded,
            "archive": f"archives/{archive_name}",
            "unpacked_dir": f"files/{name}",
            "stderr_log": f"logs/{name}.tar.stderr.log",
            "pull": {
                "archive_bytes": ab,
                "sha256": sha256_file(archive_local),
                "elapsed_sec": round(elapsed, 2),
                "adb_rc": adb_rc,
                "tar_warning_count": len(warnings),
                "tar_warnings_sample": warnings[:10],
            },
            "unpack": stats,
        })
        print(f"  [ok] archive={ab}B sha256={manifest['mounts'][-1]['pull']['sha256'][:16]}... files={stats['files']} dirs={stats['dirs']} warnings={len(warnings)}", flush=True)

    # file-index.tsv final
    (out / "metadata" / "file-index.tsv").write_text("\n".join(file_index_lines) + "\n", encoding="utf-8")

    manifest["totals"] = {
        "files_unpacked": total_files,
        "unpacked_bytes": total_unpacked,
        "finished_at_utc": datetime.now(timezone.utc).isoformat(),
    }
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False), encoding="utf-8")

    # README
    readme = [
        "DJI Goggles 3 (e3t_zv902) - Snapshot espejo (snapshot.py)",
        "=" * 60,
        f"Device serial : {manifest['device_serial']}",
        f"Started (UTC) : {manifest['started_at_utc']}",
        f"Finished (UTC): {manifest['totals']['finished_at_utc']}",
        "",
        "Layout identico a 'My Backup' para diff directo:",
        "  files/ archives/ metadata/ logs/ manifest.json",
        "",
        "Mounts incluidos:",
    ]
    for mm in manifest["mounts"]:
        if "pull" in mm and "archive_bytes" in mm.get("pull", {}):
            readme.append(f"  - {mm['name']:18} ({mm['remote']}): {mm['pull']['archive_bytes']} B, sha256 {mm['pull']['sha256'][:24]}...")
        else:
            readme.append(f"  - {mm['name']:18} ({mm['remote']}): FAIL")
    (out / "README.txt").write_text("\n".join(readme) + "\n", encoding="utf-8")

    print(f"\n[done] snapshot en {out}")
    return 0


def do_list(adb, serial):
    r = subprocess.run([adb, "devices"], capture_output=True, text=True)
    print(r.stdout)
    return 0


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)

    tk = sub.add_parser("take")
    tk.add_argument("--out", required=True)
    tk.add_argument("--adb", default=DEFAULT_ADB)
    tk.add_argument("--serial", default=None)
    tk.add_argument("--mounts", default=",".join(n for n, _, _ in MOUNTS),
                    help="Coma separada: " + ",".join(n for n, _, _ in MOUNTS))

    ls = sub.add_parser("list")
    ls.add_argument("--adb", default=DEFAULT_ADB)
    ls.add_argument("--serial", default=None)

    a = ap.parse_args()
    if a.cmd == "take":
        mounts = []
        wanted = [x.strip() for x in a.mounts.split(",") if x.strip()]
        for n, r, e in MOUNTS:
            if n in wanted:
                mounts.append((n, r, e))
        return take_snapshot(Path(a.out), a.adb, a.serial, mounts)
    if a.cmd == "list":
        return do_list(a.adb, a.serial)


if __name__ == "__main__":
    sys.exit(main() or 0)

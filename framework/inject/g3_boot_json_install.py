#!/usr/bin/env python3
"""g3_boot_json_install.py — Goggles 3 (e3t_zv902, fw 1400/1600) ro.boot.json
configuration installer and reverter for libwtfg3_loader.so (MIT, OpenDJI).

Design (clean-room, derived from static analysis of stock libduml_frwk.so on
G3 01.00.1400 build 32055 and 01.00.1600 build 38460):
  - Never ships DJI firmware or dji.json. At install time, reads stock
    /system/etc/dji.json directly from the connected device and transforms it
    into a strict superset at /vendor/etc/wtfg3.json (21 chars <= 31 limit).
  - Adds ONE self_lib entry under process.dji_glasses pointing to
    /vendor/lib64/libwtfg3_loader.so.
  - Appends ro.boot.json=/vendor/etc/wtfg3.json to /vendor/default.prop while
    preserving the existing file inode, permissions, and SELinux label.
  - Never touches /system (dm-verity protected). Only writes /vendor and
    backups/state under /data/local/tmp/wtfg3.

Hard firmware limits validated offline and before any write:
  - ro.boot.json path length <= 31 bytes (strncpy 0x1f in duss_get_json_name_from_cmdline)
  - process domain name length <= 15 bytes (prctl PR_GET_NAME)
  - self_lib entries per domain <= 8 (DAT_002c5a60)
  - total HAL dlopen handles (1 primary + self_lib) <= 9 (on_hal_lib_opened)
  - output JSON must be valid JSON and a strict superset of stock dji.json
    (shared by 64 stock processes)

Device scope (CONTRIBUTING.md §9):
  - Fail-closed gate: requires ro.product.device == "e3t_zv902" AND
    ro.build.version.incremental in {"32055", "38460"} (G3 01.00.1400/1600).
  - Refuses N3 (e3t_zv300) and any unverified device or firmware build.

Safety (CONTRIBUTING.md §4):
  - Read-only --dry-run is the default mode.
  - --check / --selftest run completely offline without touching any device.
  - --install and --revert require explicit --yes --i-own-this-device flags
    and are intended ONLY for manual, owner-authorized execution on hardware.
  - Status: UNTESTED ON LIVE HARDWARE (host-verified only).

Usage:
  python3 tools/root/g3_boot_json_install.py --selftest
  python3 tools/root/g3_boot_json_install.py --check --input-json path/to/dji.json
  python3 tools/root/g3_boot_json_install.py --dry-run [--input-json path/to/dji.json]
  python3 tools/root/g3_boot_json_install.py --install --loader mods/build/libwtfg3_loader.so --yes --i-own-this-device
  python3 tools/root/g3_boot_json_install.py --revert --yes --i-own-this-device
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import json
import os
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile

# ── Verified G3 device/build gate (CONTRIBUTING.md §9.3) ──────────────────
SUPPORTED_DEVICE = "e3t_zv902"
SUPPORTED_BUILDS = {
    "32055": "01.00.1400",
    "38460": "01.00.1600",
}

# ── Verified firmware limits (libduml_frwk.so G3 1400/1600) ───────────────
MAX_BOOT_JSON_PATH_LEN = 31   # strncpy(..., 0x1f) into 32-byte global buffer
MAX_DOMAIN_NAME_LEN = 15      # prctl(PR_GET_NAME) 16-byte buffer incl. NUL
MAX_SELF_LIB_ENTRIES = 8      # DAT_002c5a60 table limit
MAX_HAL_HANDLES = 9           # 1 primary libduml_hal.so + up to 8 self_lib

# ── Default on-device paths ───────────────────────────────────────────────
STOCK_DJI_JSON = "/system/etc/dji.json"
DEFAULT_JSON_DST = "/vendor/etc/wtfg3.json"             # 21 chars <= 31
DEFAULT_LOADER_DST = "/vendor/lib64/libwtfg3_loader.so"
DEFAULT_VENDOR_PROP = "/vendor/default.prop"
DEFAULT_TARGET_DOMAIN = "dji_glasses"                  # 11 chars <= 15
DEFAULT_STATE_DIR = "/data/local/tmp/wtfg3"
DEFAULT_BACKUP_DIR = "/data/local/tmp/wtfg3/backup"
DEFAULT_PROP_BACKUP = "/data/local/tmp/wtfg3/backup/default.prop.stock"
DEFAULT_PROP_SHA256 = "/data/local/tmp/wtfg3/backup/default.prop.stock.sha256"

# Stock SELinux labels from G3 /vendor/etc/file_contexts:
#   /(vendor|system/vendor)(/.*)?      u:object_r:vendor_file:s0
#   /(vendor|system/vendor)/etc(/.*)?  u:object_r:vendor_configs_file:s0
SELINUX_VENDOR_FILE = "u:object_r:vendor_file:s0"
SELINUX_VENDOR_CONFIGS = "u:object_r:vendor_configs_file:s0"

PROP_KEY = "ro.boot.json"
EM_AARCH64 = 183

BANNER = """\
*** MANUAL / OWNER-AUTHORIZED HARDWARE OPERATION WARNING ***
This tool manages a boot-persistent ro.boot.json configuration in /vendor on
DJI Goggles 3 (e3t_zv902, fw 01.00.1400/01.00.1600 ONLY):
  - Writes ONLY /vendor/etc/wtfg3.json, /vendor/lib64/libwtfg3_loader.so,
    /vendor/default.prop (in-place preserving inode/mode/SELinux context),
    and backups under /data/local/tmp/wtfg3/backup/.
  - NEVER writes /system (dm-verity protected).
  - Always remounts /vendor back to read-only before exiting.
  - Kill switch: adb shell 'touch /data/local/tmp/wtfg3/DISABLED'
  - Revert:      python3 tools/root/g3_boot_json_install.py --revert --yes --i-own-this-device
Status: UNTESTED ON LIVE HARDWARE. Use only on your own G3 hardware.
"""


class ValidationError(ValueError):
    """Raised when any precondition, firmware limit, or invariant fails."""


# ── Pure offline validation & transformation helpers ──────────────────────

def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def validate_device_identity(device: str, incremental: str) -> str:
    """Fail-closed identity gate (CONTRIBUTING.md §9.3).

    Returns the matched firmware release string (e.g. '01.00.1600') or raises
    ValidationError on any mismatch.
    """
    dev = (device or "").strip()
    inc = (incremental or "").strip()
    if dev != SUPPORTED_DEVICE:
        raise ValidationError(
            f"unsupported device {dev!r} (only {SUPPORTED_DEVICE!r} is verified; "
            "refusing to modify unverified hardware such as N3)"
        )
    if inc not in SUPPORTED_BUILDS:
        supported = ", ".join(f"{k} ({v})" for k, v in sorted(SUPPORTED_BUILDS.items()))
        raise ValidationError(
            f"unsupported G3 incremental build {inc!r} (verified builds: {supported})"
        )
    return SUPPORTED_BUILDS[inc]


def validate_paths_and_domain(
    json_dst: str,
    loader_dst: str,
    domain: str,
) -> None:
    """Validate hard firmware and SELinux path/length constraints."""
    if not json_dst or not json_dst.startswith("/vendor/"):
        raise ValidationError(
            f"json destination must live under /vendor/ (got {json_dst!r}); /system is dm-verity"
        )
    if len(json_dst.encode("ascii")) > MAX_BOOT_JSON_PATH_LEN:
        raise ValidationError(
            f"ro.boot.json path {json_dst!r} is {len(json_dst)} bytes "
            f"(exceeds firmware 31-byte strncpy limit)"
        )
    if any(ch in json_dst for ch in ("\r", "\n", " ", "\t")):
        raise ValidationError(f"json destination contains whitespace/newline: {json_dst!r}")

    if not loader_dst or not loader_dst.startswith("/vendor/"):
        raise ValidationError(
            f"loader path must live under /vendor/ (got {loader_dst!r}); "
            "dji_services cannot dlopen shared objects from /data"
        )
    if not loader_dst.endswith(".so"):
        raise ValidationError(f"loader path must end with .so (got {loader_dst!r})")
    if any(ch in loader_dst for ch in ("\r", "\n", " ", "\t")):
        raise ValidationError(f"loader path contains whitespace/newline: {loader_dst!r}")

    if not domain:
        raise ValidationError("target process domain must be non-empty")
    if len(domain.encode("ascii")) > MAX_DOMAIN_NAME_LEN:
        raise ValidationError(
            f"process domain {domain!r} is {len(domain)} bytes "
            f"(exceeds 15-byte prctl PR_GET_NAME limit)"
        )


def validate_aarch64_elf(path: str) -> None:
    """Verify local loader artifact is an aarch64 (ARM64) little-endian ELF shared object."""
    if not os.path.isfile(path):
        raise ValidationError(f"loader binary not found: {path}")
    with open(path, "rb") as f:
        hdr = f.read(20)
    if len(hdr) < 20 or hdr[:4] != b"\x7fELF":
        raise ValidationError(f"{path} is not a valid ELF file")
    ei_class = hdr[4]
    ei_data = hdr[5]
    e_type, e_machine = struct.unpack("<HH", hdr[16:20])
    if ei_class != 2 or ei_data != 1:
        raise ValidationError(
            f"{path} is not 64-bit little-endian ELF (class={ei_class}, data={ei_data})"
        )
    if e_machine != EM_AARCH64:
        raise ValidationError(
            f"{path} is not an aarch64 ELF (e_machine={e_machine}, expected {EM_AARCH64})"
        )
    if e_type != 3:  # ET_DYN
        raise ValidationError(
            f"{path} is not a shared object (e_type={e_type}, expected 3 ET_DYN)"
        )


def verify_superset(stock: dict, transformed: dict, domain: str, loader_dst: str) -> None:
    """Assert that `transformed` is a strict superset of `stock` differing ONLY
    in `process[domain].self_lib` (which must contain all stock entries plus
    `loader_dst`)."""
    if not isinstance(stock, dict) or not isinstance(transformed, dict):
        raise ValidationError("both stock and transformed configs must be JSON objects")

    for k, v in stock.items():
        if k not in transformed:
            raise ValidationError(f"superset violated: missing top-level key {k!r}")
        if k != "process":
            if transformed[k] != v:
                raise ValidationError(f"superset violated: top-level key {k!r} was modified")

    stock_proc = stock.get("process")
    trans_proc = transformed.get("process")
    if not isinstance(stock_proc, dict) or not isinstance(trans_proc, dict):
        raise ValidationError("missing or invalid 'process' object")

    for proc_name, proc_val in stock_proc.items():
        if proc_name not in trans_proc:
            raise ValidationError(f"superset violated: missing process.{proc_name}")
        if proc_name != domain:
            if trans_proc[proc_name] != proc_val:
                raise ValidationError(
                    f"superset violated: unrelated domain process.{proc_name} was modified"
                )
        else:
            if not isinstance(proc_val, dict) or not isinstance(trans_proc[proc_name], dict):
                raise ValidationError(f"process.{domain} must be an object")
            for dk, dv in proc_val.items():
                if dk == "self_lib":
                    continue
                if dk not in trans_proc[proc_name] or trans_proc[proc_name][dk] != dv:
                    raise ValidationError(
                        f"superset violated: process.{domain}.{dk} was modified"
                    )

    self_libs = trans_proc[domain].get("self_lib")
    if not isinstance(self_libs, list):
        raise ValidationError(f"process.{domain}.self_lib must be a list")
    if len(self_libs) > MAX_SELF_LIB_ENTRIES:
        raise ValidationError(
            f"process.{domain}.self_lib has {len(self_libs)} entries "
            f"(exceeds firmware max {MAX_SELF_LIB_ENTRIES})"
        )
    if 1 + len(self_libs) > MAX_HAL_HANDLES:
        raise ValidationError(
            f"total HAL handles {1 + len(self_libs)} exceeds firmware max {MAX_HAL_HANDLES}"
        )

    names = [item.get("name") for item in self_libs if isinstance(item, dict)]
    if len(names) != len(self_libs):
        raise ValidationError(f"process.{domain}.self_lib contains non-object entry")
    if names.count(loader_dst) != 1:
        raise ValidationError(
            f"process.{domain}.self_lib must contain {loader_dst!r} exactly once "
            f"(found {names.count(loader_dst)})"
        )
    stock_self_libs = stock_proc[domain].get("self_lib", [])
    if isinstance(stock_self_libs, list):
        for orig_item in stock_self_libs:
            if orig_item not in self_libs:
                raise ValidationError(
                    f"superset violated: stock self_lib entry {orig_item!r} dropped"
                )


def transform_dji_json(
    stock_text: str,
    loader_dst: str = DEFAULT_LOADER_DST,
    domain: str = DEFAULT_TARGET_DOMAIN,
    json_dst: str = DEFAULT_JSON_DST,
) -> tuple[str, dict]:
    """Parse stock dji.json text, insert one self_lib entry under
    process.<domain>, validate all RE limits + superset invariant, and return
    (serialized_json_lf, parsed_dict)."""
    validate_paths_and_domain(json_dst, loader_dst, domain)

    try:
        stock = json.loads(stock_text)
    except json.JSONDecodeError as exc:
        raise ValidationError(f"stock dji.json is not valid JSON: {exc}") from exc

    if not isinstance(stock, dict):
        raise ValidationError("stock dji.json root must be a JSON object")
    if "process" not in stock or not isinstance(stock["process"], dict):
        raise ValidationError("stock dji.json missing 'process' object")
    if domain not in stock["process"] or not isinstance(stock["process"][domain], dict):
        raise ValidationError(f"stock dji.json missing 'process.{domain}' object")
    hal = stock.get("hal")
    if not isinstance(hal, dict) or not isinstance(hal.get("device_list"), list) or not hal["device_list"]:
        raise ValidationError("stock dji.json missing non-empty 'hal.device_list'")

    out = copy.deepcopy(stock)
    dom_obj = out["process"][domain]
    existing = dom_obj.get("self_lib")
    if existing is None:
        self_libs = []
    elif isinstance(existing, list):
        self_libs = list(existing)
    else:
        raise ValidationError(f"stock process.{domain}.self_lib is not a list")

    already = [i for i, item in enumerate(self_libs)
               if isinstance(item, dict) and item.get("name") == loader_dst]
    if not already:
        if len(self_libs) >= MAX_SELF_LIB_ENTRIES:
            raise ValidationError(
                f"cannot add self_lib: process.{domain}.self_lib already has "
                f"{len(self_libs)} entries (firmware max {MAX_SELF_LIB_ENTRIES})"
            )
        self_libs.append({"name": loader_dst})
    elif len(already) > 1:
        raise ValidationError(
            f"process.{domain}.self_lib already has duplicate {loader_dst!r} entries"
        )

    dom_obj["self_lib"] = self_libs

    # Round-trip serialize + re-parse to guarantee valid UTF-8 JSON output.
    serialized = json.dumps(out, indent=4, ensure_ascii=False) + "\n"
    reparsed = json.loads(serialized)
    verify_superset(stock, reparsed, domain, loader_dst)
    return serialized, reparsed


def update_default_prop(
    prop_text: str,
    json_dst: str = DEFAULT_JSON_DST,
    allow_replace_other: bool = False,
) -> tuple[str, bool]:
    """Add or verify `ro.boot.json=<json_dst>` in /vendor/default.prop content.

    Preserves all existing lines verbatim (normalized to LF). Refuses to
    overwrite an existing ro.boot.json pointing to an unknown/third-party path
    unless allow_replace_other=True. Returns (new_text, changed).
    """
    if len(json_dst.encode("ascii")) > MAX_BOOT_JSON_PATH_LEN:
        raise ValidationError(
            f"ro.boot.json value {json_dst!r} exceeds {MAX_BOOT_JSON_PATH_LEN} bytes"
        )
    lines = prop_text.replace("\r\n", "\n").replace("\r", "\n").splitlines()
    target_line = f"{PROP_KEY}={json_dst}"

    out_lines: list[str] = []
    found = False
    changed = False
    for line in lines:
        stripped = line.strip()
        if stripped.startswith(f"{PROP_KEY}="):
            existing_val = stripped.split("=", 1)[1].strip()
            if existing_val == json_dst:
                if not found:
                    out_lines.append(target_line)
                    found = True
                else:
                    changed = True  # deduplicate repeated identical lines
            elif allow_replace_other:
                if not found:
                    out_lines.append(target_line)
                    found = True
                changed = True
            else:
                raise ValidationError(
                    f"/vendor/default.prop already sets {PROP_KEY}={existing_val!r} "
                    "(refusing to overwrite another configuration; revert it first)"
                )
        else:
            out_lines.append(line)

    if not found:
        out_lines.append(target_line)
        changed = True

    new_text = "\n".join(out_lines) + "\n"
    return new_text, changed


def revert_default_prop(prop_text: str, json_dst: str = DEFAULT_JSON_DST) -> tuple[str, bool]:
    """Remove only the OpenDJI `ro.boot.json=<json_dst>` line from default.prop."""
    lines = prop_text.replace("\r\n", "\n").replace("\r", "\n").splitlines()
    target_line = f"{PROP_KEY}={json_dst}"
    kept = [l for l in lines if l.strip() != target_line]
    changed = len(kept) != len(lines)
    new_text = ("\n".join(kept) + "\n") if kept else ""
    return new_text, changed


# ── ADB helpers (invoked ONLY for live --install / --revert / live dry-run) ─

def _resolve_adb(explicit: str | None = None) -> str:
    """Locate the adb binary without assuming it is on PATH.

    Order: explicit --adb, $WTFG3_ADB, PATH (shutil.which), then the repo-local
    env/platform-tools fallback (framework/inject/ -> repo root). Last resort is
    the bare name 'adb' (yields a clear WinError 2 if truly absent).
    """
    for cand in (explicit, os.environ.get("WTFG3_ADB")):
        if cand and os.path.isfile(cand):
            return cand
    on_path = shutil.which("adb")
    if on_path:
        return on_path
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    exe = "adb.exe" if os.name == "nt" else "adb"
    cand = os.path.join(root, "env", "platform-tools", "platform-tools", exe)
    if os.path.isfile(cand):
        return cand
    return "adb"


_ADB_BIN = _resolve_adb()


def adb_cmd(serial: str | None) -> list[str]:
    return [_ADB_BIN] + (["-s", serial] if serial else [])


def run_adb(*args: str, serial: str | None = None, check: bool = True, timeout: int = 30) -> subprocess.CompletedProcess:
    cmd = adb_cmd(serial) + list(args)
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    if check and r.returncode != 0:
        raise RuntimeError(f"adb failed ({' '.join(cmd)}):\n{r.stdout}{r.stderr}")
    return r


def adb_shell(command: str, serial: str | None = None, check: bool = True, timeout: int = 60) -> subprocess.CompletedProcess:
    return run_adb("shell", command, serial=serial, check=check, timeout=timeout)


def check_live_preconditions(serial: str | None, allow_enforcing: bool = False) -> tuple[str, str, str]:
    """Verify connected device is rooted G3 (e3t_zv902, build 32055 or 38460)
    with /vendor mounted. Fail-closed on every check."""
    devs = run_adb("devices", serial=serial).stdout
    if "\tdevice" not in devs:
        raise ValidationError("no adb device in 'device' state")

    id_out = adb_shell("id", serial=serial).stdout
    if "uid=0" not in id_out:
        raise ValidationError(f"adb shell is not uid=0 root ({id_out.strip()!r})")

    # SELinux mode gate. Per OPENDJI_B4_SELINUX_VENDOR_WRITE.md, the `su` domain (adb
    # root) has NO allow rule to create/write/relabel vendor_file / vendor_configs_file,
    # nor to write shell_data_file (/data/local/tmp); the stock policy declares ZERO
    # permissive domains. On an Enforcing device the writes below would be DENIED, which
    # could leave /vendor half-modified. Require Permissive first (via the ADB-interface
    # route; adb-root setenforce does not work on a clean unit) or an explicit override.
    enforce = adb_shell("getenforce", serial=serial, check=False).stdout.strip()
    print(f"  SELinux mode: {enforce or 'unknown'}")
    if enforce == "Enforcing" and not allow_enforcing:
        raise ValidationError(
            "SELinux is Enforcing; the su domain cannot write/relabel /vendor "
            "(vendor_file/vendor_configs_file) nor write /data/local/tmp "
            "(shell_data_file) -- see OPENDJI_B4_SELINUX_VENDOR_WRITE.md. Put the "
            "device in Permissive first, or pass --allow-enforcing to override "
            "(writes may be denied)."
        )

    device = adb_shell("getprop ro.product.device", serial=serial).stdout.strip()
    incremental = adb_shell("getprop ro.build.version.incremental", serial=serial).stdout.strip()
    fw_release = validate_device_identity(device, incremental)

    mounts = adb_shell("mount", serial=serial).stdout
    vendor_mount = next((l for l in mounts.splitlines() if " /vendor " in l), "")
    if not vendor_mount:
        raise ValidationError("/vendor mount not found on device")

    return device, incremental, fw_release


def print_plan(
    action: str,
    json_dst: str,
    loader_src: str | None,
    loader_dst: str,
    domain: str,
    input_json: str | None,
) -> None:
    print(f"== g3_boot_json_install plan ({action}, READ-ONLY DRY RUN) ==")
    print(f"  Target gate:   ro.product.device == {SUPPORTED_DEVICE}")
    print(f"                 ro.build.version.incremental in {sorted(SUPPORTED_BUILDS.keys())}")
    if action == "install":
        print("  0. PRECONDICION (B#4): SELinux debe estar en Permissive -- el dominio su no "
              "puede escribir/relabel /vendor ni escribir /data/local/tmp en Enforcing; "
              "--install aborta en Enforcing salvo --allow-enforcing.")
        print(f"  1. Read stock JSON from {input_json or STOCK_DJI_JSON} (never shipped in repo)")
        print(f"  2. Validate limits: len({json_dst!r})={len(json_dst)}<=31, "
              f"len({domain!r})={len(domain)}<=15, self_lib<=8, hal_handles<=9")
        print(f"  3. Insert process.{domain}.self_lib += [{{'name': {loader_dst!r}}}] (superset check)")
        print(f"  4. Verify ELF aarch64 header of {loader_src or '<--loader required>'}")
        print(f"  5. Backup {DEFAULT_VENDOR_PROP} -> {DEFAULT_PROP_BACKUP} (+ sha256)")
        print(f"  6. Remount /vendor rw (restored to ro in finally block)")
        print(f"  7. Write {json_dst} (chmod 0644, chcon {SELINUX_VENDOR_CONFIGS})")
        print(f"  8. Write {loader_dst} (chmod 0755, chcon {SELINUX_VENDOR_FILE})")
        print(f"  9. Update {DEFAULT_VENDOR_PROP} in-place (preserving inode/mode/SELinux context):")
        print(f"       + {PROP_KEY}={json_dst}")
        print(f" 10. Create {DEFAULT_STATE_DIR} (kill switch: {DEFAULT_STATE_DIR}/DISABLED)")
        print(" 11. sync && mount -o remount,ro /vendor")
    else:
        print("  1. Verify G3 device/build gate + adb root")
        print("  2. Remount /vendor rw (restored to ro in finally block)")
        print(f"  3. Restore {DEFAULT_VENDOR_PROP} in-place from {DEFAULT_PROP_BACKUP} "
              "(SHA-256 verified) or strip OpenDJI ro.boot.json line")
        print(f"  4. Remove {json_dst} and {loader_dst}")
        print("  5. sync && mount -o remount,ro /vendor")


def execute_install(args: argparse.Namespace) -> int:
    if not args.loader:
        raise ValidationError("--install requires --loader <path/to/libwtfg3_loader.so>")
    validate_paths_and_domain(args.json_dst, args.loader_dst, args.domain)
    validate_aarch64_elf(args.loader)

    device, incremental, fw_release = check_live_preconditions(args.serial, allow_enforcing=args.allow_enforcing)
    print(f"Verified target: {device} fw {fw_release} (build {incremental})")

    # Read stock /system/etc/dji.json directly from the device (never shipped).
    stock_json = adb_shell(f"cat {shlex.quote(STOCK_DJI_JSON)}", serial=args.serial).stdout
    new_json, _ = transform_dji_json(stock_json, args.loader_dst, args.domain, args.json_dst)
    new_json_bytes = new_json.encode("utf-8")
    new_json_sha = sha256_bytes(new_json_bytes)

    stock_prop = adb_shell(f"cat {shlex.quote(DEFAULT_VENDOR_PROP)}", serial=args.serial).stdout
    stock_prop_bytes = stock_prop.encode("utf-8")
    stock_prop_sha = sha256_bytes(stock_prop_bytes)
    new_prop, prop_changed = update_default_prop(stock_prop, args.json_dst)
    new_prop_bytes = new_prop.encode("utf-8")

    with open(args.loader, "rb") as lf:
        loader_sha = sha256_bytes(lf.read())

    # Stage generated files in a temporary local directory before adb push.
    with tempfile.TemporaryDirectory(prefix="wtfg3_g3_install_") as td:
        local_json = os.path.join(td, "wtfg3.json")
        local_prop = os.path.join(td, "default.prop.new")
        local_prop_bak = os.path.join(td, "default.prop.stock")
        local_prop_sha = os.path.join(td, "default.prop.stock.sha256")
        with open(local_json, "wb") as f:
            f.write(new_json_bytes)
        with open(local_prop, "wb") as f:
            f.write(new_prop_bytes)
        with open(local_prop_bak, "wb") as f:
            f.write(stock_prop_bytes)
        with open(local_prop_sha, "w", encoding="utf-8", newline="\n") as f:
            f.write(f"{stock_prop_sha}  {DEFAULT_VENDOR_PROP}\n")

        stage_dir = f"{DEFAULT_STATE_DIR}/.stage"
        adb_shell(f"mkdir -p {shlex.quote(DEFAULT_BACKUP_DIR)} {shlex.quote(stage_dir)}", serial=args.serial)

        # Save stock backup once (do not clobber an existing stock backup).
        has_bak = adb_shell(
            f"[ -f {shlex.quote(DEFAULT_PROP_BACKUP)} ] && echo YES || echo NO",
            serial=args.serial,
        ).stdout.strip()
        if has_bak != "YES":
            run_adb("push", local_prop_bak, DEFAULT_PROP_BACKUP, serial=args.serial)
            run_adb("push", local_prop_sha, DEFAULT_PROP_SHA256, serial=args.serial)
            print(f"Saved stock backup: {DEFAULT_PROP_BACKUP} (sha256={stock_prop_sha[:16]}...)")

        staged_json = f"{stage_dir}/wtfg3.json"
        staged_loader = f"{stage_dir}/libwtfg3_loader.so"
        staged_prop = f"{stage_dir}/default.prop.new"
        run_adb("push", local_json, staged_json, serial=args.serial)
        run_adb("push", args.loader, staged_loader, serial=args.serial)
        run_adb("push", local_prop, staged_prop, serial=args.serial)

        remounted_rw = False
        try:
            adb_shell("mount -o remount,rw /vendor", serial=args.serial)
            remounted_rw = True

            # Capture existing /vendor/default.prop permissions/context for verification.
            prop_meta = adb_shell(f"ls -Z -i {shlex.quote(DEFAULT_VENDOR_PROP)}", serial=args.serial).stdout.strip()
            print(f"Stock default.prop metadata: {prop_meta}")

            # Install /vendor/etc/wtfg3.json atomically.
            json_tmp = f"{args.json_dst}.wtfg3_tmp"
            adb_shell(
                f"cp {shlex.quote(staged_json)} {shlex.quote(json_tmp)} && "
                f"chmod 0644 {shlex.quote(json_tmp)} && "
                f"chcon {SELINUX_VENDOR_CONFIGS} {shlex.quote(json_tmp)} && "
                f"sync && mv {shlex.quote(json_tmp)} {shlex.quote(args.json_dst)}",
                serial=args.serial,
            )

            # Install /vendor/lib64/libwtfg3_loader.so atomically.
            loader_tmp = f"{args.loader_dst}.wtfg3_tmp"
            adb_shell(
                f"cp {shlex.quote(staged_loader)} {shlex.quote(loader_tmp)} && "
                f"chmod 0755 {shlex.quote(loader_tmp)} && "
                f"chcon {SELINUX_VENDOR_FILE} {shlex.quote(loader_tmp)} && "
                f"sync && mv {shlex.quote(loader_tmp)} {shlex.quote(args.loader_dst)}",
                serial=args.serial,
            )

            # Update /vendor/default.prop IN-PLACE (`cat >`) so inode, mode, and SELinux label stay intact.
            if prop_changed:
                adb_shell(
                    f"cat {shlex.quote(staged_prop)} > {shlex.quote(DEFAULT_VENDOR_PROP)} && sync",
                    serial=args.serial,
                )

            # Verify installed digests before remounting ro.
            dev_json_sha = adb_shell(f"sha256sum {shlex.quote(args.json_dst)}", serial=args.serial).stdout.split()[0]
            dev_loader_sha = adb_shell(f"sha256sum {shlex.quote(args.loader_dst)}", serial=args.serial).stdout.split()[0]
            if dev_json_sha != new_json_sha or dev_loader_sha != loader_sha:
                raise RuntimeError(
                    f"SHA-256 verification failed (json={dev_json_sha} vs {new_json_sha}, "
                    f"loader={dev_loader_sha} vs {loader_sha})"
                )

            adb_shell(f"rm -rf {shlex.quote(stage_dir)} && sync", serial=args.serial)
        finally:
            if remounted_rw:
                adb_shell("mount -o remount,ro /vendor", serial=args.serial, check=False)

    print("Install complete (/vendor remounted ro).")
    print(f"  JSON:   {args.json_dst} (sha256={new_json_sha[:16]}...)")
    print(f"  Loader: {args.loader_dst} (sha256={loader_sha[:16]}...)")
    print(f"  Kill switch: adb shell 'touch {DEFAULT_STATE_DIR}/DISABLED'")
    print("  Reboot manually to test; verify with `adb shell tail -30 /data/local/tmp/wtfg3/loader.log`.")
    return 0


def execute_revert(args: argparse.Namespace) -> int:
    validate_paths_and_domain(args.json_dst, args.loader_dst, args.domain)
    device, incremental, fw_release = check_live_preconditions(args.serial, allow_enforcing=args.allow_enforcing)
    print(f"Verified target: {device} fw {fw_release} (build {incremental})")

    has_bak = adb_shell(
        f"[ -f {shlex.quote(DEFAULT_PROP_BACKUP)} ] && echo YES || echo NO",
        serial=args.serial,
    ).stdout.strip()

    remounted_rw = False
    try:
        adb_shell("mount -o remount,rw /vendor", serial=args.serial)
        remounted_rw = True

        if has_bak == "YES":
            # Verify backup integrity if sha256 file exists.
            bak_sha_out = adb_shell(
                f"[ -f {shlex.quote(DEFAULT_PROP_SHA256)} ] && cat {shlex.quote(DEFAULT_PROP_SHA256)} || true",
                serial=args.serial,
            ).stdout.strip()
            if bak_sha_out:
                expected_sha = bak_sha_out.split()[0]
                actual_sha = adb_shell(
                    f"sha256sum {shlex.quote(DEFAULT_PROP_BACKUP)}", serial=args.serial
                ).stdout.split()[0]
                if actual_sha != expected_sha:
                    raise ValidationError(
                        f"backup SHA-256 mismatch ({actual_sha} != {expected_sha}); refusing blind restore"
                    )
            adb_shell(
                f"cat {shlex.quote(DEFAULT_PROP_BACKUP)} > {shlex.quote(DEFAULT_VENDOR_PROP)} && sync",
                serial=args.serial,
            )
            print(f"Restored {DEFAULT_VENDOR_PROP} in-place from {DEFAULT_PROP_BACKUP}")
        else:
            cur_prop = adb_shell(f"cat {shlex.quote(DEFAULT_VENDOR_PROP)}", serial=args.serial).stdout
            reverted, changed = revert_default_prop(cur_prop, args.json_dst)
            if changed:
                with tempfile.TemporaryDirectory(prefix="wtfg3_g3_revert_") as td:
                    local_rev = os.path.join(td, "default.prop.rev")
                    with open(local_rev, "wb") as f:
                        f.write(reverted.encode("utf-8"))
                    staged_rev = f"{DEFAULT_STATE_DIR}/.default.prop.rev"
                    adb_shell(f"mkdir -p {shlex.quote(DEFAULT_STATE_DIR)}", serial=args.serial)
                    run_adb("push", local_rev, staged_rev, serial=args.serial)
                    adb_shell(
                        f"cat {shlex.quote(staged_rev)} > {shlex.quote(DEFAULT_VENDOR_PROP)} && "
                        f"rm -f {shlex.quote(staged_rev)} && sync",
                        serial=args.serial,
                    )
                print(f"Stripped {PROP_KEY}={args.json_dst} from {DEFAULT_VENDOR_PROP} (no backup found)")
            else:
                print(f"{DEFAULT_VENDOR_PROP} did not contain {PROP_KEY}={args.json_dst}")

        adb_shell(
            f"rm -f {shlex.quote(args.json_dst)} {shlex.quote(args.loader_dst)} && sync",
            serial=args.serial,
        )
    finally:
        if remounted_rw:
            adb_shell("mount -o remount,ro /vendor", serial=args.serial, check=False)

    print("Revert complete (/vendor remounted ro).")
    return 0


# ── Offline --selftest suite ──────────────────────────────────────────────

def _make_sample_stock_json() -> str:
    sample = {
        "hal": {
            "device_list": [
                {"name": "/dev/wl_vdec0", "attach": "duss_hal_attach_vdec", "detach": "duss_hal_detach_vdec"},
                {"name": "/dev/dji_disp0", "attach": "duss_hal_attach_disp", "detach": "duss_hal_detach_disp"},
            ]
        },
        "blackbox": {
            "storage": {"partitions": ["/blackbox"]},
            "flow_stat_info": {"enable": 1},
        },
        "process": {
            "dji_glasses": {
                "log": {"default_level": "info"},
                "blackbox": {"active": 1, "base_dir": "/blackbox/dji_glasses"},
                "gls_battery": {"interval": 1000},
            },
            "dji_media_serve": {
                "self_lib": [{"name": "libduml_vcodec.so"}],
            },
            "dji_sys": {
                "log": {"default_level": "info"},
            },
        },
    }
    return json.dumps(sample, indent=4) + "\n"


def run_selftest() -> int:
    passed = 0
    failed = 0

    def expect(name: str, cond: bool) -> None:
        nonlocal passed, failed
        if cond:
            passed += 1
        else:
            failed += 1
            print(f"  [FAIL] {name}", file=sys.stderr)

    def expect_raises(name: str, fn) -> None:
        nonlocal passed, failed
        try:
            fn()
        except ValidationError:
            passed += 1
            return
        failed += 1
        print(f"  [FAIL] {name} (expected ValidationError)", file=sys.stderr)

    # 1. Device + build gate (fail-closed)
    expect("accept G3 1400 (32055)", validate_device_identity("e3t_zv902", "32055") == "01.00.1400")
    expect("accept G3 1600 (38460)", validate_device_identity("e3t_zv902", "38460") == "01.00.1600")
    expect_raises("reject N3 e3t_zv300", lambda: validate_device_identity("e3t_zv300", "32055"))
    expect_raises("reject unknown G3 build 1500", lambda: validate_device_identity("e3t_zv902", "35000"))
    expect_raises("reject empty device", lambda: validate_device_identity("", "38460"))

    # 2. Path & domain hard firmware limits
    expect("default paths pass limits", len(DEFAULT_JSON_DST) <= MAX_BOOT_JSON_PATH_LEN)
    validate_paths_and_domain("/vendor/etc/wtfg3.json", "/vendor/lib64/libwtfg3_loader.so", "dji_glasses")
    passed += 1
    exact_31 = "/vendor/etc/12345678901234.json"
    expect("31-char json path length check", len(exact_31) == 31)
    validate_paths_and_domain(exact_31, DEFAULT_LOADER_DST, "123456789012345")
    passed += 1
    expect_raises("reject 32-char json path (>31 limit)",
                  lambda: validate_paths_and_domain("/vendor/etc/123456789012345.json", DEFAULT_LOADER_DST, "dji_glasses"))
    expect_raises("reject /system json path (dm-verity)",
                  lambda: validate_paths_and_domain("/system/etc/wtfg3.json", DEFAULT_LOADER_DST, "dji_glasses"))
    expect_raises("reject /data loader path (SELinux dji_services)",
                  lambda: validate_paths_and_domain(DEFAULT_JSON_DST, "/data/local/tmp/libwtfg3_loader.so", "dji_glasses"))
    expect_raises("reject 16-char domain (>15 prctl limit)",
                  lambda: validate_paths_and_domain(DEFAULT_JSON_DST, DEFAULT_LOADER_DST, "dji_glasses_1234"))

    # 3. Stock JSON transformation & superset invariant
    stock_text = _make_sample_stock_json()
    stock_obj = json.loads(stock_text)
    out_text, out_obj = transform_dji_json(stock_text)
    expect("output is valid LF JSON", "\r" not in out_text and out_text.endswith("\n"))
    expect("self_lib added to process.dji_glasses",
           out_obj["process"]["dji_glasses"]["self_lib"] == [{"name": DEFAULT_LOADER_DST}])
    expect("other domains untouched",
           out_obj["process"]["dji_media_serve"] == stock_obj["process"]["dji_media_serve"]
           and out_obj["process"]["dji_sys"] == stock_obj["process"]["dji_sys"])
    expect("hal + blackbox untouched",
           out_obj["hal"] == stock_obj["hal"] and out_obj["blackbox"] == stock_obj["blackbox"])

    # Idempotence: transforming already-transformed JSON produces identical result.
    out_text2, out_obj2 = transform_dji_json(out_text)
    expect("transform is idempotent", out_obj2 == out_obj and len(out_obj2["process"]["dji_glasses"]["self_lib"]) == 1)

    # Reject >8 self_lib entries.
    full_obj = copy.deepcopy(stock_obj)
    full_obj["process"]["dji_glasses"]["self_lib"] = [{"name": f"/vendor/lib64/lib{i}.so"} for i in range(8)]
    expect_raises("reject 9th self_lib entry (>8 limit)",
                  lambda: transform_dji_json(json.dumps(full_obj)))

    # Allow 7 existing + 1 new = 8 entries (9 total HAL handles incl. libduml_hal.so).
    seven_obj = copy.deepcopy(stock_obj)
    seven_obj["process"]["dji_glasses"]["self_lib"] = [{"name": f"/vendor/lib64/lib{i}.so"} for i in range(7)]
    _, eight_out = transform_dji_json(json.dumps(seven_obj))
    expect("allow 7 existing + 1 loader = 8 self_lib entries",
           len(eight_out["process"]["dji_glasses"]["self_lib"]) == 8)

    # Reject malformed JSON and missing process.dji_glasses.
    expect_raises("reject malformed JSON", lambda: transform_dji_json("{not valid json"))
    no_gls = copy.deepcopy(stock_obj)
    del no_gls["process"]["dji_glasses"]
    expect_raises("reject JSON missing process.dji_glasses", lambda: transform_dji_json(json.dumps(no_gls)))

    # Superset verifier catches unauthorized tampering.
    tampered = copy.deepcopy(out_obj)
    tampered["blackbox"]["flow_stat_info"]["enable"] = 0
    expect_raises("verify_superset detects blackbox modification",
                  lambda: verify_superset(stock_obj, tampered, DEFAULT_TARGET_DOMAIN, DEFAULT_LOADER_DST))

    # 4. /vendor/default.prop update + revert
    stock_prop = (
        "#\n# ADDITIONAL VENDOR DEFAULT PROPERTIES\n#\n"
        "ro.vndk.version=28\nro.dji.build.version=10.00.67.17\n"
    )
    prop_after, changed = update_default_prop(stock_prop)
    expect("default.prop adds ro.boot.json line",
           changed and f"{PROP_KEY}={DEFAULT_JSON_DST}\n" in prop_after and "\r" not in prop_after)
    prop_idem, changed_idem = update_default_prop(prop_after)
    expect("default.prop update is idempotent", (not changed_idem) and prop_idem == prop_after)
    prop_rev, rev_changed = revert_default_prop(prop_after)
    expect("default.prop revert restores exact stock bytes", rev_changed and prop_rev == stock_prop)
    expect_raises(
        "refuse overwriting unknown third-party ro.boot.json",
        lambda: update_default_prop(stock_prop + "ro.boot.json=/vendor/etc/other.json\n"),
    )

    # 5. ELF architecture validation
    with tempfile.TemporaryDirectory(prefix="wtfg3_elf_test_") as td:
        arm64_elf = os.path.join(td, "ok.so")
        x86_elf = os.path.join(td, "x86.so")
        not_elf = os.path.join(td, "bad.so")
        with open(arm64_elf, "wb") as f:
            f.write(b"\x7fELF\x02\x01\x01" + b"\x00" * 9 + struct.pack("<HH", 3, EM_AARCH64))
        with open(x86_elf, "wb") as f:
            f.write(b"\x7fELF\x02\x01\x01" + b"\x00" * 9 + struct.pack("<HH", 3, 62))
        with open(not_elf, "wb") as f:
            f.write(b"not an elf file at all")
        validate_aarch64_elf(arm64_elf)
        passed += 1
        expect_raises("reject x86_64 ELF", lambda: validate_aarch64_elf(x86_elf))
        expect_raises("reject non-ELF", lambda: validate_aarch64_elf(not_elf))

    if failed == 0:
        print(f"g3_boot_json_install selftest: OK ({passed} checks passed)")
        return 0
    print(f"g3_boot_json_install selftest: FAILED ({passed} passed, {failed} failed)", file=sys.stderr)
    return 1


def main() -> int:
    ap = argparse.ArgumentParser(
        description="G3 (e3t_zv902, fw 1400/1600) ro.boot.json loader installer/reverter (read-only dry-run by default)."
    )
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--dry-run", action="store_true", help="print plan without modifying anything (default)")
    mode.add_argument("--check", action="store_true", help="validate --input-json offline (or run selftest if omitted)")
    mode.add_argument("--selftest", action="store_true", help="run offline unit tests")
    mode.add_argument("--install", action="store_true", help="install onto connected G3 (requires --yes --i-own-this-device)")
    mode.add_argument("--revert", action="store_true", help="revert changes on connected G3 (requires --yes --i-own-this-device)")

    ap.add_argument("--input-json", default=None, help="offline stock dji.json path for --check or --dry-run")
    ap.add_argument("--loader", default=None, help="path to aarch64 libwtfg3_loader.so")
    ap.add_argument("--json-dst", default=DEFAULT_JSON_DST, help=f"device JSON path <=31 chars (default: {DEFAULT_JSON_DST})")
    ap.add_argument("--loader-dst", default=DEFAULT_LOADER_DST, help=f"device loader path (default: {DEFAULT_LOADER_DST})")
    ap.add_argument("--domain", default=DEFAULT_TARGET_DOMAIN, help=f"process domain <=15 chars (default: {DEFAULT_TARGET_DOMAIN})")
    ap.add_argument("--serial", default=None, help="adb -s SERIAL")
    ap.add_argument("--adb", default=None, help="path to adb binary (else $WTFG3_ADB, PATH, or repo env/platform-tools)")
    ap.add_argument("--yes", action="store_true", help="confirm hardware write (must be paired with --i-own-this-device)")
    ap.add_argument("--i-own-this-device", action="store_true", help="acknowledge manual execution on own hardware")
    ap.add_argument("--allow-enforcing", action="store_true", help="proceed even if SELinux is Enforcing (writes to /vendor,/data/local/tmp may be denied; see B#4)")
    args = ap.parse_args()
    global _ADB_BIN
    _ADB_BIN = _resolve_adb(args.adb)

    try:
        if args.selftest:
            return run_selftest()

        if args.check:
            validate_paths_and_domain(args.json_dst, args.loader_dst, args.domain)
            if args.loader:
                validate_aarch64_elf(args.loader)
                print(f"OK: loader ELF aarch64 verified ({args.loader})")
            if args.input_json:
                with open(args.input_json, "r", encoding="utf-8") as f:
                    raw = f.read()
                out_text, out_obj = transform_dji_json(raw, args.loader_dst, args.domain, args.json_dst)
                print(
                    f"OK: offline JSON check passed "
                    f"(domains={len(out_obj['process'])}, hal_devices={len(out_obj['hal']['device_list'])}, "
                    f"self_lib={len(out_obj['process'][args.domain]['self_lib'])}, "
                    f"out_bytes={len(out_text.encode('utf-8'))})"
                )
                return 0
            return run_selftest()

        print(BANNER)
        validate_paths_and_domain(args.json_dst, args.loader_dst, args.domain)

        if args.install:
            if not (args.yes and args.i_own_this_device):
                print_plan("install", args.json_dst, args.loader, args.loader_dst, args.domain, args.input_json)
                print("\nDRY RUN ONLY. Re-run with --install --loader <so> --yes --i-own-this-device to execute manually.")
                return 0
            return execute_install(args)

        if args.revert:
            if not (args.yes and args.i_own_this_device):
                print_plan("revert", args.json_dst, args.loader, args.loader_dst, args.domain, args.input_json)
                print("\nDRY RUN ONLY. Re-run with --revert --yes --i-own-this-device to execute manually.")
                return 0
            return execute_revert(args)

        # Default: read-only --dry-run
        print_plan("install", args.json_dst, args.loader, args.loader_dst, args.domain, args.input_json)
        if args.input_json:
            with open(args.input_json, "r", encoding="utf-8") as f:
                raw = f.read()
            out_text, out_obj = transform_dji_json(raw, args.loader_dst, args.domain, args.json_dst)
            print(
                f"Offline JSON preview: valid superset "
                f"(domains={len(out_obj['process'])}, hal_devices={len(out_obj['hal']['device_list'])}, "
                f"out_bytes={len(out_text.encode('utf-8'))})"
            )
        print("\nDRY RUN ONLY (default). No device or file was modified.")
        return 0

    except (ValidationError, OSError, RuntimeError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())

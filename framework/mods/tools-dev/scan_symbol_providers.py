#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""List which DSOs of an executable's load group define given dynamic symbols.

A mod is dlopen()ed with RTLD_LOCAL by the wtfg3 loader. Bionic resolves its
undefined symbols against the global group first (executable, LD_PRELOAD and
the executable's DT_NEEDED closure in BFS order) and only then against the
mod's own local group. A stock library that defines a symbol such as
__android_log_write therefore replaces the liblog implementation for the mod.

Usage:
  scan_symbol_providers.py --root <rootfs> --exe system/bin/dji_glasses \
      [--lib-dir system/lib64 --lib-dir vendor/lib64] [--symbol NAME ...]

Requires llvm-readelf and llvm-nm (set LLVM_BIN or put them on PATH).
Read-only; no device access.
"""
import argparse
import os
import shutil
import subprocess
import sys

DEFAULT_SYMBOLS = [
    "__android_log_write", "__android_log_print", "__android_log_vprint",
    "__android_log_buf_write", "__android_log_buf_print",
    "__android_log_is_loggable", "__android_log_assert",
]


def tool(name):
    base = os.environ.get("LLVM_BIN", "")
    for candidate in (name, name + ".exe"):
        path = os.path.join(base, candidate) if base else shutil.which(candidate)
        if path and os.path.isfile(path):
            return path
    sys.exit(f"{name} not found; set LLVM_BIN")


def run(args):
    return subprocess.run(args, capture_output=True, text=True, check=False).stdout


def needed(readelf, path):
    out = []
    for line in run([readelf, "-d", path]).splitlines():
        if "(NEEDED)" in line and "[" in line:
            out.append(line.split("[", 1)[1].split("]", 1)[0])
    return out


def defined(nm, path):
    names = set()
    for line in run([nm, "-D", "--defined-only", path]).splitlines():
        parts = line.split()
        if parts:
            names.add(parts[-1].split("@", 1)[0])
    return names


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", required=True)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--lib-dir", action="append",
                    default=None, help="relative to --root; repeatable")
    ap.add_argument("--symbol", action="append", default=None)
    args = ap.parse_args()
    lib_dirs = args.lib_dir or ["system/lib64", "vendor/lib64"]
    symbols = args.symbol or DEFAULT_SYMBOLS
    readelf, nm = tool("llvm-readelf"), tool("llvm-nm")

    def locate(name):
        for d in lib_dirs:
            path = os.path.join(args.root, d, name)
            if os.path.isfile(path):
                return path
        return None

    exe = os.path.join(args.root, args.exe)
    order, seen, queue = [exe], set(), [exe]
    while queue:
        current = queue.pop(0)
        for name in needed(readelf, current):
            if name in seen:
                continue
            seen.add(name)
            path = locate(name)
            if not path:
                print(f"missing: {name}")
                continue
            order.append(path)
            queue.append(path)

    print(f"global group (BFS, {len(order)} objects):")
    hits = {s: [] for s in symbols}
    for index, path in enumerate(order):
        rel = os.path.relpath(path, args.root).replace(os.sep, "/")
        names = defined(nm, path)
        found = [s for s in symbols if s in names]
        print(f"  {index:3d} {rel}" + (f"  defines: {', '.join(found)}" if found else ""))
        for s in found:
            hits[s].append(rel)
    print("first provider per symbol (what an RTLD_LOCAL mod binds to):")
    for s in symbols:
        print(f"  {s}: {hits[s][0] if hits[s] else '(none in global group)'}"
              + (f"  [also: {', '.join(hits[s][1:])}]" if len(hits[s]) > 1 else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())

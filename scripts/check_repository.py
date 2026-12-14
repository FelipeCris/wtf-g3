"""Keep visualRea lightweight. Uses only Python's standard library and Git."""

import argparse
import os
from pathlib import Path
import subprocess
import sys

MAX_BYTES = 5 * 1024 * 1024


def git(*args, data=None):
    result = subprocess.run(
        ["git", *args], input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE
    )
    if result.returncode not in (0,):
        raise RuntimeError(result.stderr.decode("utf-8", errors="replace").strip())
    return result.stdout


def check_ignored(paths):
    if not paths:
        return []
    result = subprocess.run(
        ["git", "check-ignore", "--no-index", "-z", "--stdin"],
        input=b"\0".join(paths) + b"\0",
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    if result.returncode not in (0, 1):
        raise RuntimeError(result.stderr.decode("utf-8", errors="replace"))
    return [f"Ruta excluida: {os.fsdecode(p)}" for p in result.stdout.split(b"\0") if p]


def check_blobs(objects):
    if not objects:
        return []
    output = git("cat-file", "--batch-check=%(objectname) %(objecttype) %(objectsize)",
                 data=b"\n".join(objects) + b"\n")
    errors = []
    for row in output.splitlines():
        oid, kind, size = row.split()
        if kind == b"blob" and int(size) > MAX_BYTES:
            errors.append(f"Archivo de {int(size):,} bytes: {objects[oid]}")
    return errors


def main():
    parser = argparse.ArgumentParser(description="Limite de 5 MiB y exclusiones de visualRea")
    parser.add_argument("mode", choices=("staged", "history", "worktree"))
    mode = parser.parse_args().mode
    os.chdir(os.fsdecode(git("rev-parse", "--show-toplevel").strip()))
    if mode == "worktree":
        paths = set(git("ls-files", "--cached", "--others", "--exclude-standard", "-z").split(b"\0")) - {b""}
        errors = check_ignored(sorted(paths))
        for name in sorted(paths):
            path = Path(os.fsdecode(name))
            if path.is_file() and path.stat().st_size > MAX_BYTES:
                errors.append(f"Archivo de {path.stat().st_size:,} bytes: {path}")
    elif mode == "staged":
        paths, objects, errors = [], {}, []
        for entry in git("ls-files", "--stage", "-z").split(b"\0"):
            if not entry:
                continue
            metadata, path = entry.split(b"\t", 1)
            _, oid, stage = metadata.split()
            if stage != b"0":
                errors.append(f"Conflicto sin resolver: {os.fsdecode(path)}")
            else:
                paths.append(path)
                objects[oid] = os.fsdecode(path)
        errors += check_ignored(paths) + check_blobs(objects)
    else:
        objects = {}
        for row in git("rev-list", "--objects", "--all").splitlines():
            oid, _, path = row.partition(b" ")
            objects[oid] = os.fsdecode(path) or oid.decode("ascii")
        errors = check_blobs(objects)
    if errors:
        print("Publicacion bloqueada (limite: 5 MiB por archivo):", file=sys.stderr)
        for error in errors:
            print(f"  {error}", file=sys.stderr)
        print("Guarda los artefactos pesados en una carpeta ignorada; conserva solo notas y manifiestos.", file=sys.stderr)
        return 1
    print(f"OK: politica de archivos ligeros ({mode}, maximo 5 MiB).")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError) as exc:
        print(f"No se pudo validar el repositorio: {exc}", file=sys.stderr)
        sys.exit(1)

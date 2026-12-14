#!/usr/bin/env python3
"""
diff_snapshots.py — Compara dos snapshots (estructura espejo de "My Backup") (Fase C / D3)

Niveles de comparación:
  1. Archive level: sha256 + size por mount (rápido)
  2. File level: tree walk de files/<mount> con sha256 por archivo (detallado)

Uso:
  python diff_snapshots.py <baseline_dir> <after_dir> --report diff_report.md [--files-only system,vendor]

Salida: informe markdown con:
  - MOUNTS: agregados / eliminados / modificados (archive hash)
  - FILES: agregados / eliminados / modificados (por mount, con sha256)
"""
import argparse
import hashlib
import json
import sys
from pathlib import Path


def sha256_file(p: Path, chunk=1 << 20):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        while True:
            b = f.read(chunk)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def load_manifest(root: Path):
    p = root / "manifest.json"
    if not p.exists():
        return None
    return json.loads(p.read_text(encoding="utf-8"))


def tree_files(root: Path, mounts=None):
    """Devuelve {relative_path: (size, sha256)} para files/<mount>/..."""
    out = {}
    base = root / "files"
    if not base.exists():
        return out
    for mount_dir in sorted(base.iterdir()):
        if not mount_dir.is_dir():
            continue
        if mounts and mount_dir.name not in mounts:
            continue
        for fp in mount_dir.rglob("*"):
            if fp.is_file() and not fp.name.endswith(".symlink"):
                rel = fp.relative_to(base).as_posix()
                try:
                    out[rel] = (fp.stat().st_size, sha256_file(fp))
                except Exception:
                    pass
    return out


def diff_manifests(base_m, after_m):
    lines = []
    b_mounts = {m["name"]: m for m in (base_m or {}).get("mounts", []) if isinstance(m, dict)}
    a_mounts = {m["name"]: m for m in (after_m or {}).get("mounts", []) if isinstance(m, dict)}

    added = sorted(set(a_mounts) - set(b_mounts))
    removed = sorted(set(b_mounts) - set(a_mounts))
    common = sorted(set(b_mounts) & set(a_mounts))

    lines.append("## 1. Montañas / archives (nivel de tar)\n")
    lines.append("| Mount | Baseline sha256 | After sha256 | Baseline size | After size | Estado |")
    lines.append("|---|---|---|---|---|---|")
    for n in common:
        b = b_mounts[n].get("pull", {})
        a = a_mounts[n].get("pull", {})
        bh = b.get("sha256", "?")
        ah = a.get("sha256", "?")
        bs = b.get("archive_bytes", 0)
        asz = a.get("archive_bytes", 0)
        state = "MODIFICADO" if bh != ah else ("OK" if bh == ah else "?")
        if bs != asz:
            state += " (size diff)"
        lines.append(f"| {n} | `{bh[:16]}…` | `{ah[:16]}…` | {bs:,} | {asz:,} | **{state}** |")
    for n in added:
        a = a_mounts[n].get("pull", {})
        lines.append(f"| {n} | — | `{a.get('sha256','?')[:16]}…` | — | {a.get('archive_bytes',0):,} | **AGREGADO** |")
    for n in removed:
        b = b_mounts[n].get("pull", {})
        lines.append(f"| {n} | `{b.get('sha256','?')[:16]}…` | — | {b.get('archive_bytes',0):,} | — | **ELIMINADO** |")
    return lines, added, removed, common


def diff_trees(base_root: Path, after_root: Path, mounts=None):
    bf = tree_files(base_root, mounts)
    af = tree_files(after_root, mounts)

    added = sorted(set(af) - set(bf))
    removed = sorted(set(bf) - set(af))
    modified = []
    for k in sorted(set(bf) & set(af)):
        if bf[k][1] != af[k][1]:
            modified.append(k)

    lines = []
    lines.append("## 2. Archivos (nivel de tree)\n")
    lines.append(f"- **Agregados:** {len(added)}")
    lines.append(f"- **Eliminados:** {len(removed)}")
    lines.append(f"- **Modificados:** {len(modified)}")
    lines.append("")

    if added:
        lines.append("### Archivos agregados\n| Ruta | Size | SHA-256 |")
        lines.append("|---|---|---|")
        for k in added[:500]:
            lines.append(f"| `{k}` | {af[k][0]:,} | `{af[k][1][:24]}…` |")
        if len(added) > 500:
            lines.append(f"| ... y {len(added)-500} más | | |")
        lines.append("")
    if removed:
        lines.append("### Archivos eliminados\n| Ruta | Size (baseline) | SHA-256 |")
        lines.append("|---|---|---|")
        for k in removed[:500]:
            lines.append(f"| `{k}` | {bf[k][0]:,} | `{bf[k][1][:24]}…` |")
        if len(removed) > 500:
            lines.append(f"| ... y {len(removed)-500} más | | |")
        lines.append("")
    if modified:
        lines.append("### Archivos modificados\n| Ruta | Size base→after | SHA base | SHA after |")
        lines.append("|---|---|---|---|")
        for k in modified[:500]:
            lines.append(f"| `{k}` | {bf[k][0]:,} → {af[k][0]:,} | `{bf[k][1][:16]}…` | `{af[k][1][:16]}…` |")
        if len(modified) > 500:
            lines.append(f"| ... y {len(modified)-500} más | | | |")
        lines.append("")
    if not (added or removed or modified):
        lines.append("**0 cambios detectados al nivel de archivo.**\n")
    return lines, len(added) + len(removed) + len(modified)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("baseline")
    ap.add_argument("after")
    ap.add_argument("--report", required=True)
    ap.add_argument("--files-only", default=None, help="Restringir diff de archivos a estos mounts (coma separada)")
    a = ap.parse_args()

    base_root = Path(a.baseline)
    after_root = Path(a.after)
    mounts = [x.strip() for x in a.files_only.split(",")] if a.files_only else None

    bm = load_manifest(base_root)
    am = load_manifest(after_root)

    out = []
    out.append("# DIFF de snapshots")
    out.append(f"- **Baseline:** `{base_root}`")
    out.append(f"- **After:** `{after_root}`")
    out.append("")

    mlines, added_m, removed_m, common_m = diff_manifests(bm, am)
    out.extend(mlines)
    out.append("")

    flines, total_changes = diff_trees(base_root, after_root, mounts)
    out.extend(flines)

    out.append("## Resumen ejecutivo")
    out.append(f"- Mounts agregados: {len(added_m)} | eliminados: {len(removed_m)} | comunes: {len(common_m)}")
    out.append(f"- Cambios totales de archivos (agregados+eliminados+modificados): **{total_changes}**")
    out.append("")

    rep = Path(a.report)
    rep.parent.mkdir(parents=True, exist_ok=True)
    rep.write_text("\n".join(out), encoding="utf-8")
    print(f"[ok] reporte en {rep}")
    print(f"[resumen] cambios de archivos: {total_changes}")
    return 0


if __name__ == "__main__":
    sys.exit(main() or 0)

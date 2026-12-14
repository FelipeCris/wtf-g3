#!/usr/bin/env python3
"""Static forensic analyzer for the 19 extracted thirdparty capsule members.
Pure Python stdlib (no execution of target binaries/scripts).
"""
import base64
import hashlib
import io
import json
import os
import re
import struct
import tarfile
import zipfile
import gzip
from pathlib import Path

CAPSULE_DIR = Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_extracted")
OUT_JSON = Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_static_analysis.json")

ET_NAMES = {0: "ET_NONE", 1: "ET_REL", 2: "ET_EXEC", 3: "ET_DYN", 4: "ET_CORE"}
EM_NAMES = {183: "EM_AARCH64 (ARM64)", 40: "EM_ARM", 62: "EM_X86_64", 3: "EM_386"}
SHT_NAMES = {
    0: "SHT_NULL", 1: "SHT_PROGBITS", 2: "SHT_SYMTAB", 3: "SHT_STRTAB",
    4: "SHT_RELA", 5: "SHT_HASH", 6: "SHT_DYNAMIC", 7: "SHT_NOTE",
    8: "SHT_NOBITS", 9: "SHT_REL", 11: "SHT_DYNSYM", 14: "SHT_INIT_ARRAY",
    15: "SHT_FINI_ARRAY", 0x6ffffff6: "SHT_GNU_HASH", 0x6ffffffd: "SHT_GNU_VERDEF",
    0x6ffffffe: "SHT_GNU_VERNEED", 0x6fffffff: "SHT_GNU_VERSYM",
}
STB_NAMES = {0: "LOCAL", 1: "GLOBAL", 2: "WEAK"}
STT_NAMES = {0: "NOTYPE", 1: "OBJECT", 2: "FUNC", 3: "SECTION", 4: "FILE", 6: "TLS"}
DT_NEEDED = 1
DT_STRTAB = 5
DT_SONAME = 14
DT_RPATH = 15
DT_RUNPATH = 29
DT_INIT = 12
DT_FINI = 13
DT_FLAGS_1 = 0x6ffffffb
DF_1_PIE = 0x08000000

PT_INTERP = 3


def read_cstr(buf: bytes, offset: int) -> str:
    if offset < 0 or offset >= len(buf):
        return ""
    end = buf.find(b"\x00", offset)
    if end == -1:
        end = len(buf)
    return buf[offset:end].decode("utf-8", errors="replace")


def parse_elf64(data: bytes) -> dict:
    if len(data) < 64 or data[:4] != b"\x7fELF":
        return {"error": "Not an ELF file"}
    ei_class = data[4]
    ei_data = data[5]
    ei_osabi = data[7]
    if ei_class != 2 or ei_data != 1:
        return {"error": f"Unsupported ELF class={ei_class} data={ei_data}"}

    (
        e_type, e_machine, e_version, e_entry, e_phoff, e_shoff,
        e_flags, e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx
    ) = struct.unpack_from("<HHIQQQIHHHHHH", data, 16)

    # Program headers (find PT_INTERP)
    interp = None
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_flags, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align = struct.unpack_from("<IIQQQQQQ", data, off)
        if p_type == PT_INTERP:
            interp = data[p_offset:p_offset + p_filesz].rstrip(b"\x00").decode("utf-8", errors="replace")

    # Section headers
    raw_sections = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh = struct.unpack_from("<IIQQQQIIQQ", data, off)
        raw_sections.append({
            "idx": i,
            "sh_name": sh[0],
            "sh_type": sh[1],
            "sh_flags": sh[2],
            "sh_addr": sh[3],
            "sh_offset": sh[4],
            "sh_size": sh[5],
            "sh_link": sh[6],
            "sh_info": sh[7],
            "sh_addralign": sh[8],
            "sh_entsize": sh[9],
        })

    shstrtab = b""
    if 0 <= e_shstrndx < len(raw_sections):
        s = raw_sections[e_shstrndx]
        shstrtab = data[s["sh_offset"]:s["sh_offset"] + s["sh_size"]]

    sections = []
    sec_by_name = {}
    for s in raw_sections:
        name = read_cstr(shstrtab, s["sh_name"])
        entry = {
            "idx": s["idx"],
            "name": name,
            "type": SHT_NAMES.get(s["sh_type"], hex(s["sh_type"])),
            "addr": hex(s["sh_addr"]),
            "offset": hex(s["sh_offset"]),
            "size": s["sh_size"],
            "flags": hex(s["sh_flags"]),
            "sh_link": s["sh_link"],
            "sh_entsize": s["sh_entsize"],
            "_off": s["sh_offset"],
        }
        sections.append(entry)
        if name:
            sec_by_name[name] = entry

    # Parse .dynamic
    needed = []
    soname = None
    rpath = None
    runpath = None
    is_pie = False
    dynstr = b""
    if ".dynstr" in sec_by_name:
        ds = sec_by_name[".dynstr"]
        dynstr = data[ds["_off"]:ds["_off"] + ds["size"]]

    if ".dynamic" in sec_by_name:
        dyn = sec_by_name[".dynamic"]
        off = dyn["_off"]
        end = off + dyn["size"]
        while off + 16 <= end:
            d_tag, d_val = struct.unpack_from("<qQ", data, off)
            off += 16
            if d_tag == 0:
                break
            if d_tag == DT_NEEDED:
                needed.append(read_cstr(dynstr, d_val))
            elif d_tag == DT_SONAME:
                soname = read_cstr(dynstr, d_val)
            elif d_tag == DT_RPATH:
                rpath = read_cstr(dynstr, d_val)
            elif d_tag == DT_RUNPATH:
                runpath = read_cstr(dynstr, d_val)
            elif d_tag == DT_FLAGS_1:
                if d_val & DF_1_PIE:
                    is_pie = True

    # Parse .dynsym
    imports = []
    exports = []
    if ".dynsym" in sec_by_name:
        dsym = sec_by_name[".dynsym"]
        entsize = dsym["sh_entsize"] or 24
        off = dsym["_off"]
        count = dsym["size"] // entsize
        for i in range(count):
            st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from("<IBBHQQ", data, off + i * entsize)
            sym_name = read_cstr(dynstr, st_name)
            if not sym_name:
                continue
            bind = STB_NAMES.get(st_info >> 4, str(st_info >> 4))
            stype = STT_NAMES.get(st_info & 0xf, str(st_info & 0xf))
            rec = {"name": sym_name, "bind": bind, "type": stype, "value": hex(st_value), "size": st_size}
            if st_shndx == 0:
                imports.append(rec)
            else:
                exports.append(rec)

    # Check if stripped (has .symtab?)
    has_symtab = ".symtab" in sec_by_name

    # Build-id / notes
    notes = []
    for s in sections:
        if s["type"] == "SHT_NOTE":
            nd = data[s["_off"]:s["_off"] + s["size"]]
            if len(nd) >= 12:
                namesz, descsz, ntype = struct.unpack_from("<III", nd, 0)
                nname = nd[12:12 + namesz].rstrip(b"\x00").decode("utf-8", errors="replace")
                desc_off = 12 + ((namesz + 3) & ~3)
                ndesc = nd[desc_off:desc_off + descsz]
                notes.append({"section": s["name"], "name": nname, "type": ntype, "desc_hex": ndesc.hex()})

    # Extract printable ASCII strings (len >= 5) from .rodata and .data (or whole file if small)
    string_sources = []
    for sname in (".rodata", ".data.rel.ro", ".data"):
        if sname in sec_by_name:
            s = sec_by_name[sname]
            string_sources.append((sname, data[s["_off"]:s["_off"] + s["size"]]))
    if not string_sources:
        string_sources.append(("full", data))

    pat = re.compile(rb"[ -~]{5,240}")
    all_strings = []
    seen = set()
    for _, chunk in string_sources:
        for m in pat.finditer(chunk):
            st = m.group(0).decode("ascii", errors="ignore")
            if st not in seen:
                seen.add(st)
                all_strings.append(st)

    # Filter interesting strings (paths, thirdparty/capsule/opkg/recovery/crypto/env/commands/errors/urls/json)
    kw_pat = re.compile(
        r"(/blackbox|/vendor|/system|/data|/tmp|/etc|/dev|/proc|thirdparty|capsule|opkg|recovery|bootstrap|"
        r"installer|bundle|ipk|ed25519|sha256|aes|gcm|hkdf|seal|vartd|plb1|duml|adb|gps\.default|"
        r"default\.prop|policy|device\.access|watchdog|mount|chmod|chown|unlink|rename|exec|popen|"
        r"system\(|sig|pub|verify|ticket|receipt|evidence|wrap|nonce|certificate|VPSIGN|"
        r"expected-|firmware|hardware|gui|font|core|plugin|remove|removal|rollback|commit|stage|"
        r"http|https|usage:|Usage:|--[a-zA-Z0-9_-]{2,})",
        re.IGNORECASE,
    )
    interesting_strings = [s for s in all_strings if kw_pat.search(s)]

    # Clean internal _off
    clean_sections = [{k: v for k, v in s.items() if not k.startswith("_")} for s in sections]

    return {
        "class": "ELF64",
        "endian": "little",
        "osabi": ei_osabi,
        "type": ET_NAMES.get(e_type, hex(e_type)) + (" (PIE)" if e_type == 3 and is_pie else ""),
        "machine": EM_NAMES.get(e_machine, hex(e_machine)),
        "entry": hex(e_entry),
        "phnum": e_phnum,
        "shnum": e_shnum,
        "interp": interp,
        "soname": soname,
        "rpath": rpath,
        "runpath": runpath,
        "has_symtab": has_symtab,
        "needed": needed,
        "notes": notes,
        "sections": clean_sections,
        "imports_count": len(imports),
        "imports": [x["name"] for x in imports],
        "exports_count": len(exports),
        "exports": [f"{x['name']} ({x['type']}/{x['bind']})" for x in exports[:200]],
        "total_unique_rodata_strings": len(all_strings),
        "interesting_strings_count": len(interesting_strings),
        "interesting_strings_sample": interesting_strings[:400],
        "first_100_strings": all_strings[:100],
    }


def inspect_bundle(path: Path, data: bytes) -> dict:
    info = {
        "size": len(data),
        "magic_hex": data[:32].hex(),
        "magic_ascii": "".join(chr(b) if 32 <= b < 127 else "." for b in data[:64]),
    }
    # Try tar (plain or gzipped)
    try:
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:*") as tf:
            members = []
            for m in tf.getmembers():
                m_info = {"name": m.name, "size": m.size, "type": m.type.decode("ascii", errors="replace"), "mode": oct(m.mode)}
                if m.isfile() and m.size <= 8192 and (m.name.endswith((".json", ".txt", ".sig", ".pub", ".conf", ".sh")) or "manifest" in m.name.lower()):
                    f = tf.extractfile(m)
                    if f:
                        raw = f.read()
                        m_info["sha256"] = hashlib.sha256(raw).hexdigest()
                        try:
                            m_info["preview"] = raw.decode("utf-8")
                        except UnicodeDecodeError:
                            m_info["preview_hex"] = raw[:64].hex()
                elif m.isfile():
                    f = tf.extractfile(m)
                    if f:
                        raw = f.read()
                        m_info["sha256"] = hashlib.sha256(raw).hexdigest()
                        m_info["magic_hex"] = raw[:16].hex()
                        # If .ipk (ar or tar.gz), inspect control metadata
                        if m.name.endswith(".ipk"):
                            m_info["ipk_contents"] = inspect_ipk_bytes(raw)
                members.append(m_info)
            info["container"] = "tar"
            info["members"] = members
            return info
    except Exception as e:
        info["tar_err"] = str(e)

    # Try zip
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as zf:
            info["container"] = "zip"
            info["members"] = [{"name": zi.filename, "size": zi.file_size, "compress_size": zi.compress_size} for zi in zf.infolist()]
            return info
    except Exception as e:
        info["zip_err"] = str(e)

    # Check if custom header with embedded JSON or tar
    # Search for gzip magic or tar ustar or JSON
    if data[:4].isascii():
        # Check if 4-byte or 8-byte header followed by length + JSON
        pass
    gz_pos = data.find(b"\x1f\x8b\x08")
    ustar_pos = data.find(b"ustar")
    info["first_gzip_offset"] = gz_pos
    info["first_ustar_offset"] = ustar_pos
    # Try parsing VBDL / VBND / similar custom format: check readable strings in first 4KB
    pat = re.compile(rb"[ -~]{4,200}")
    info["header_strings"] = [m.group(0).decode("ascii", errors="ignore") for m in pat.finditer(data[:4096])][:50]
    return info


def inspect_ipk_bytes(raw: bytes) -> dict:
    res = {"size": len(raw), "magic": raw[:16].hex()}
    # ipk can be tar.gz (OpenWrt) or ar archive (Debian/opkg)
    if raw.startswith(b"\x1f\x8b"):
        try:
            with tarfile.open(fileobj=io.BytesIO(raw), mode="r:gz") as tf:
                res["format"] = "tar.gz"
                res["entries"] = [m.name for m in tf.getmembers()]
                for m in tf.getmembers():
                    if m.name.endswith("control.tar.gz"):
                        cf = tf.extractfile(m)
                        if cf:
                            with tarfile.open(fileobj=io.BytesIO(cf.read()), mode="r:gz") as ctf:
                                res["control_files"] = [cm.name for cm in ctf.getmembers()]
                                for cm in ctf.getmembers():
                                    if cm.name.endswith("control") and cm.isfile():
                                        res["control_text"] = ctf.extractfile(cm).read().decode("utf-8", errors="replace")
                    elif m.name.endswith("data.tar.gz"):
                        df = tf.extractfile(m)
                        if df:
                            with tarfile.open(fileobj=io.BytesIO(df.read()), mode="r:gz") as dtf:
                                res["data_files"] = [{"name": dm.name, "size": dm.size} for dm in dtf.getmembers()]
        except Exception as e:
            res["err"] = str(e)
    elif raw.startswith(b"!<arch>\n"):
        res["format"] = "ar"
        pos = 8
        entries = []
        while pos + 60 <= len(raw):
            hdr = raw[pos:pos + 60]
            name = hdr[:16].decode("ascii", errors="replace").strip().rstrip("/")
            size = int(hdr[48:58].decode("ascii").strip())
            body = raw[pos + 60:pos + 60 + size]
            entries.append({"name": name, "size": size})
            if name == "control.tar.gz":
                try:
                    with tarfile.open(fileobj=io.BytesIO(body), mode="r:gz") as ctf:
                        res["control_files"] = [cm.name for cm in ctf.getmembers()]
                        for cm in ctf.getmembers():
                            if cm.name.endswith("control") and cm.isfile():
                                res["control_text"] = ctf.extractfile(cm).read().decode("utf-8", errors="replace")
                except Exception as e:
                    res["control_err"] = str(e)
            elif name == "data.tar.gz":
                try:
                    with tarfile.open(fileobj=io.BytesIO(body), mode="r:gz") as dtf:
                        res["data_files"] = [{"name": dm.name, "size": dm.size} for dm in dtf.getmembers()]
                except Exception as e:
                    res["data_err"] = str(e)
            pos += 60 + size + (size % 2)
        res["entries"] = entries
    return res


def main():
    files = sorted(CAPSULE_DIR.iterdir(), key=lambda p: p.name)
    results = {"count": len(files), "members": {}, "elfs": {}, "keys": {}, "bundle": {}}

    for p in files:
        if not p.is_file():
            continue
        data = p.read_bytes()
        sha256 = hashlib.sha256(data).hexdigest()
        md5 = hashlib.md5(data).hexdigest()
        magic = data[:16]

        if magic.startswith(b"\x7fELF"):
            kind = "ELF ARM64"
            results["elfs"][p.name] = parse_elf64(data)
        elif p.name.endswith(".pub"):
            kind = "Clave pública (binaria 32 B)"
            results["keys"][p.name] = {
                "size": len(data),
                "hex": data.hex(),
                "base64": base64.b64encode(data).decode("ascii"),
                "sha256": sha256,
            }
        elif p.name.endswith(".thirdpartybundle"):
            kind = "Bundle de paquetes"
            results["bundle"][p.name] = inspect_bundle(p, data)
        elif p.name.endswith(".sh") or data.startswith(b"#!"):
            kind = "Script shell"
        else:
            kind = "Config / texto"

        results["members"][p.name] = {
            "name": p.name,
            "kind": kind,
            "size": len(data),
            "sha256": sha256,
            "md5": md5,
            "magic_hex": magic.hex(),
        }

    OUT_JSON.write_text(json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"Analyzed {len(files)} files -> {OUT_JSON}")
    for name, m in results["members"].items():
        print(f"  {name:34s} | {m['kind']:28s} | {m['size']:10,d} B | {m['sha256'][:16]}...")
    print("\n--- KEYS ---")
    for k, v in results["keys"].items():
        print(f"  {k}: hex={v['hex']} b64={v['base64']}")
    print("\n--- BUNDLE ---")
    for k, v in results["bundle"].items():
        print(f"  {k}: container={v.get('container')} magic={v.get('magic_hex')} ascii={v.get('magic_ascii')}")
        if "members" in v:
            for bm in v["members"]:
                print(f"    - {bm['name']} ({bm['size']} B)")
    print("\n--- ELFS SUMMARY ---")
    for name, e in results["elfs"].items():
        print(f"  {name}: type={e.get('type')} arch={e.get('machine')} entry={e.get('entry')} interp={e.get('interp')} soname={e.get('soname')} symtab={e.get('has_symtab')} needed={e.get('needed')} imports={e.get('imports_count')} exports={e.get('exports_count')} strings={e.get('total_unique_rodata_strings')} interesting={e.get('interesting_strings_count')}")


if __name__ == "__main__":
    main()

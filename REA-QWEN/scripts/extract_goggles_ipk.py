#!/usr/bin/env python3
"""Extract .ipk packages from standard.thirdpartybundle (THIRDPARTYBND v1),
unpack pluginloader-goggles-ui_0.3.142_aarch64.ipk (ar + tar.gz),
and perform static ELF64 ARM64 analysis of libgoggles_ui.so.

Pure Python stdlib, read-only forensic analysis (no execution of target binaries).
"""

import hashlib
import io
import json
import os
import re
import struct
import tarfile
from pathlib import Path

BUNDLE_PATH = Path(r"<REPO_ROOT>\REA-QWEN\work\capsule_extracted\standard.thirdpartybundle")
IPK_OUT_DIR = Path(r"<REPO_ROOT>\REA-QWEN\work\ipk_extracted")
GOGGLES_UI_DIR = Path(r"<REPO_ROOT>\REA-QWEN\work\goggles_ui")
TARGET_IPK_NAME = "pluginloader-goggles-ui_0.3.142_aarch64.ipk"

ET_NAMES = {0: "ET_NONE", 1: "ET_REL", 2: "ET_EXEC", 3: "ET_DYN", 4: "ET_CORE"}
EM_NAMES = {183: "EM_AARCH64 (ARM64)", 40: "EM_ARM", 62: "EM_X86_64", 3: "EM_386"}
EI_CLASS_NAMES = {1: "ELF32", 2: "ELF64"}
EI_DATA_NAMES = {1: "LSB (little-endian)", 2: "MSB (big-endian)"}
EI_OSABI_NAMES = {0: "ELFOSABI_NONE (System V)", 3: "ELFOSABI_LINUX"}

PT_NAMES = {
    0: "PT_NULL",
    1: "PT_LOAD",
    2: "PT_DYNAMIC",
    3: "PT_INTERP",
    4: "PT_NOTE",
    5: "PT_SHLIB",
    6: "PT_PHDR",
    7: "PT_TLS",
    0x6474E550: "PT_GNU_EH_FRAME",
    0x6474E551: "PT_GNU_STACK",
    0x6474E552: "PT_GNU_RELRO",
    0x6474E553: "PT_GNU_PROPERTY",
}

SHT_NAMES = {
    0: "SHT_NULL",
    1: "SHT_PROGBITS",
    2: "SHT_SYMTAB",
    3: "SHT_STRTAB",
    4: "SHT_RELA",
    5: "SHT_HASH",
    6: "SHT_DYNAMIC",
    7: "SHT_NOTE",
    8: "SHT_NOBITS",
    9: "SHT_REL",
    11: "SHT_DYNSYM",
    14: "SHT_INIT_ARRAY",
    15: "SHT_FINI_ARRAY",
    16: "SHT_PREINIT_ARRAY",
    0x6FFFFFF5: "SHT_GNU_ATTRIBUTES",
    0x6FFFFFF6: "SHT_GNU_HASH",
    0x6FFFFFFD: "SHT_GNU_VERDEF",
    0x6FFFFFFE: "SHT_GNU_VERNEED",
    0x6FFFFFFF: "SHT_GNU_VERSYM",
    0x60000001: "SHT_ANDROID_REL",
    0x60000002: "SHT_ANDROID_RELA",
    0x60000003: "SHT_ANDROID_RELR",
    19: "SHT_RELR",
}

STB_NAMES = {0: "LOCAL", 1: "GLOBAL", 2: "WEAK", 10: "LOOS"}
STT_NAMES = {0: "NOTYPE", 1: "OBJECT", 2: "FUNC", 3: "SECTION", 4: "FILE", 5: "COMMON", 6: "TLS", 10: "GNU_IFUNC"}
STV_NAMES = {0: "DEFAULT", 1: "INTERNAL", 2: "HIDDEN", 3: "PROTECTED"}

DT_TAGS = {
    0: "DT_NULL",
    1: "DT_NEEDED",
    2: "DT_PLTRELSZ",
    3: "DT_PLTGOT",
    4: "DT_HASH",
    5: "DT_STRTAB",
    6: "DT_SYMTAB",
    7: "DT_RELA",
    8: "DT_RELASZ",
    9: "DT_RELAENT",
    10: "DT_STRSZ",
    11: "DT_SYMENT",
    12: "DT_INIT",
    13: "DT_FINI",
    14: "DT_SONAME",
    15: "DT_RPATH",
    16: "DT_SYMBOLIC",
    17: "DT_REL",
    18: "DT_RELSZ",
    19: "DT_RELENT",
    20: "DT_PLTREL",
    21: "DT_DEBUG",
    22: "DT_TEXTREL",
    23: "DT_JMPREL",
    24: "DT_BIND_NOW",
    25: "DT_INIT_ARRAY",
    26: "DT_FINI_ARRAY",
    27: "DT_INIT_ARRAYSZ",
    28: "DT_FINI_ARRAYSZ",
    29: "DT_RUNPATH",
    30: "DT_FLAGS",
    0x6FFFFFFB: "DT_FLAGS_1",
    0x6FFFFEF5: "DT_GNU_HASH",
    0x6FFFFFF0: "DT_VERSYM",
    0x6FFFFFF9: "DT_RELACOUNT",
    0x6FFFFFFE: "DT_VERNEED",
    0x6FFFFFFF: "DT_VERNEEDNUM",
    0x6FFFFFFC: "DT_VERDEF",
    0x6FFFFFFD: "DT_VERDEFNUM",
}


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def md5_bytes(data: bytes) -> str:
    return hashlib.md5(data).hexdigest()


def read_cstr(buf: bytes, offset: int) -> str:
    if offset < 0 or offset >= len(buf):
        return ""
    end = buf.find(b"\x00", offset)
    if end == -1:
        end = len(buf)
    return buf[offset:end].decode("utf-8", errors="replace")


def fmt_pflags(flags: int) -> str:
    return (
        ("R" if flags & 4 else "-")
        + ("W" if flags & 2 else "-")
        + ("X" if flags & 1 else "-")
    )


def fmt_shflags(flags: int) -> str:
    bits = [
        (0x1, "W"),
        (0x2, "A"),
        (0x4, "X"),
        (0x10, "M"),
        (0x20, "S"),
        (0x40, "I"),
        (0x80, "L"),
        (0x400, "T"),
    ]
    return "".join(ch for bit, ch in bits if flags & bit) or "-"


def parse_and_extract_thirdpartybundle(bundle_path: Path, out_dir: Path) -> dict:
    data = bundle_path.read_bytes()
    hdr_struct = struct.Struct("<8sHHIIIQ")
    magic, version, header_size, entry_count, toc_size, flags, payload_size = hdr_struct.unpack_from(data, 0)
    if magic != b"THIRDPARTYBND":
        raise ValueError(f"Unexpected magic: {magic!r}")

    pos = header_size
    toc_end = header_size + toc_size
    sig_size = 64 if flags else 0
    payload_base = toc_end + sig_size

    bundle_sig = data[toc_end:toc_end + sig_size] if sig_size else b""
    out_dir.mkdir(parents=True, exist_ok=True)

    entries = []
    for idx in range(entry_count):
        name_len, entry_flags, data_offset, data_size = struct.unpack_from("<IIQQ", data, pos)
        sha256_expected = data[pos + 24 : pos + 56].hex()
        entry_sig = data[pos + 56 : pos + 120].hex()
        name = data[pos + 120 : pos + 120 + name_len].decode("utf-8")
        pos += 120 + name_len

        abs_offset = payload_base + data_offset
        member_bytes = data[abs_offset : abs_offset + data_size]
        sha256_actual = sha256_bytes(member_bytes)
        match = (sha256_actual == sha256_expected)

        ipk_path = out_dir / name
        ipk_path.write_bytes(member_bytes)

        entries.append({
            "idx": idx,
            "name": name,
            "entry_flags": entry_flags,
            "data_offset": data_offset,
            "abs_offset": abs_offset,
            "data_size": data_size,
            "sha256_toc": sha256_expected,
            "sha256_actual": sha256_actual,
            "sha256_match": match,
            "entry_sig": entry_sig,
            "extracted_path": str(ipk_path),
        })

    assert pos == toc_end, f"TOC end mismatch: {pos} != {toc_end}"
    assert payload_base + payload_size == len(data), f"Size mismatch: {payload_base + payload_size} != {len(data)}"

    return {
        "bundle_path": str(bundle_path),
        "bundle_size": len(data),
        "bundle_sha256": sha256_bytes(data),
        "magic": magic.decode("ascii"),
        "version": version,
        "header_size": header_size,
        "entry_count": entry_count,
        "toc_size": toc_size,
        "flags": flags,
        "payload_base": payload_base,
        "payload_size": payload_size,
        "bundle_sig_hex": bundle_sig.hex(),
        "entries": entries,
    }


def parse_ar_archive(data: bytes) -> list[dict]:
    if not data.startswith(b"!<arch>\n"):
        raise ValueError(f"Not an ar archive: {data[:16]!r}")
    pos = 8
    members = []
    while pos < len(data):
        if pos % 2 == 1:
            pos += 1
        if pos + 60 > len(data):
            break
        hdr = data[pos : pos + 60]
        pos += 60
        raw_name = hdr[0:16].decode("ascii", errors="replace").strip()
        # Strip trailing '/' used in GNU ar
        name = raw_name[:-1] if raw_name.endswith("/") else raw_name
        mtime = hdr[16:28].decode("ascii", errors="replace").strip()
        uid = hdr[28:34].decode("ascii", errors="replace").strip()
        gid = hdr[34:40].decode("ascii", errors="replace").strip()
        mode = hdr[40:48].decode("ascii", errors="replace").strip()
        size = int(hdr[48:58].decode("ascii").strip())
        magic = hdr[58:60]
        if magic != b"`\n":
            raise ValueError(f"Bad ar member magic at {pos - 60}: {magic!r}")
        content = data[pos : pos + size]
        pos += size
        members.append({
            "name": name,
            "size": size,
            "mtime": mtime,
            "mode": mode,
            "sha256": sha256_bytes(content),
            "bytes": content,
        })
    return members


def safe_extract_tar_gz(tar_bytes: bytes, dest_dir: Path) -> list[dict]:
    dest_dir.mkdir(parents=True, exist_ok=True)
    records = []
    with tarfile.open(fileobj=io.BytesIO(tar_bytes), mode="r:gz") as tf:
        for m in tf.getmembers():
            norm = m.name.lstrip("./")
            if not norm:
                continue
            parts = [p for p in Path(norm).parts if p not in ("", ".", "..")]
            out_path = dest_dir.joinpath(*parts)
            rec = {
                "tar_name": m.name,
                "rel_path": "/".join(parts),
                "type": (
                    "dir" if m.isdir()
                    else "file" if m.isfile()
                    else "symlink" if m.issym()
                    else "hardlink" if m.islnk()
                    else f"other({m.type})"
                ),
                "size": m.size,
                "mode": oct(m.mode),
                "uid": m.uid,
                "gid": m.gid,
            }
            if m.isdir():
                out_path.mkdir(parents=True, exist_ok=True)
            elif m.isfile():
                out_path.parent.mkdir(parents=True, exist_ok=True)
                f = tf.extractfile(m)
                content = f.read() if f else b""
                out_path.write_bytes(content)
                rec["sha256"] = sha256_bytes(content)
                rec["md5"] = md5_bytes(content)
                rec["extracted_path"] = str(out_path)
            elif m.issym():
                rec["linkname"] = m.linkname
            records.append(rec)
    return records


def parse_elf_notes(note_bytes: bytes) -> list[dict]:
    notes = []
    pos = 0
    while pos + 12 <= len(note_bytes):
        namesz, descsz, ntype = struct.unpack_from("<III", note_bytes, pos)
        pos += 12
        name_raw = note_bytes[pos : pos + namesz]
        pos += (namesz + 3) & ~3
        desc_raw = note_bytes[pos : pos + descsz]
        pos += (descsz + 3) & ~3
        name = name_raw.rstrip(b"\x00").decode("utf-8", errors="replace")
        info = {"name": name, "type": ntype, "descsz": descsz}
        if name == "GNU" and ntype == 3:
            info["build_id"] = desc_raw.hex()
        elif name == "Android" and ntype == 1 and len(desc_raw) >= 4:
            api_level = struct.unpack_from("<I", desc_raw, 0)[0]
            info["android_api_level"] = api_level
            if len(desc_raw) >= 132:
                info["ndk_version"] = desc_raw[4:68].rstrip(b"\x00").decode("utf-8", errors="replace")
                info["ndk_build_number"] = desc_raw[68:132].rstrip(b"\x00").decode("utf-8", errors="replace")
        else:
            info["desc_hex"] = desc_raw[:64].hex()
        notes.append(info)
    return notes


def parse_elf64_full(data: bytes) -> dict:
    if len(data) < 64 or data[:4] != b"\x7fELF":
        raise ValueError("Not an ELF file")

    ei_class = data[4]
    ei_data = data[5]
    ei_version = data[6]
    ei_osabi = data[7]
    ei_abiversion = data[8]

    (
        e_type, e_machine, e_version, e_entry, e_phoff, e_shoff,
        e_flags, e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx
    ) = struct.unpack_from("<HHIQQQIHHHHHH", data, 16)

    header = {
        "magic": data[:4].hex(),
        "class": EI_CLASS_NAMES.get(ei_class, str(ei_class)),
        "endianness": EI_DATA_NAMES.get(ei_data, str(ei_data)),
        "ei_version": ei_version,
        "osabi": EI_OSABI_NAMES.get(ei_osabi, str(ei_osabi)),
        "abiversion": ei_abiversion,
        "e_type": ET_NAMES.get(e_type, hex(e_type)),
        "e_machine": EM_NAMES.get(e_machine, hex(e_machine)),
        "e_version": e_version,
        "e_entry": hex(e_entry),
        "e_phoff": hex(e_phoff),
        "e_shoff": hex(e_shoff),
        "e_flags": hex(e_flags),
        "e_ehsize": e_ehsize,
        "e_phentsize": e_phentsize,
        "e_phnum": e_phnum,
        "e_shentsize": e_shentsize,
        "e_shnum": e_shnum,
        "e_shstrndx": e_shstrndx,
    }

    # Program headers
    pheaders = []
    interp = None
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_flags, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align = struct.unpack_from("<IIQQQQQQ", data, off)
        ph = {
            "idx": i,
            "type": PT_NAMES.get(p_type, hex(p_type)),
            "flags": fmt_pflags(p_flags),
            "flags_raw": p_flags,
            "offset": hex(p_offset),
            "vaddr": hex(p_vaddr),
            "paddr": hex(p_paddr),
            "filesz": p_filesz,
            "memsz": p_memsz,
            "align": hex(p_align),
            "_offset": p_offset,
            "_vaddr": p_vaddr,
        }
        if p_type == 3:  # PT_INTERP
            interp = data[p_offset : p_offset + p_filesz].rstrip(b"\x00").decode("utf-8", errors="replace")
        pheaders.append(ph)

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
        shstrtab = data[s["sh_offset"] : s["sh_offset"] + s["sh_size"]]

    sections = []
    sec_by_name = {}
    for s in raw_sections:
        name = read_cstr(shstrtab, s["sh_name"])
        entry = {
            "idx": s["idx"],
            "name": name,
            "type": SHT_NAMES.get(s["sh_type"], hex(s["sh_type"])),
            "flags": fmt_shflags(s["sh_flags"]),
            "flags_raw": hex(s["sh_flags"]),
            "addr": hex(s["sh_addr"]),
            "offset": hex(s["sh_offset"]),
            "size": s["sh_size"],
            "link": s["sh_link"],
            "info": s["sh_info"],
            "align": s["sh_addralign"],
            "entsize": s["sh_entsize"],
            "_off": s["sh_offset"],
            "_addr": s["sh_addr"],
        }
        sections.append(entry)
        if name:
            sec_by_name[name] = entry

    # Check coverage of PT_LOAD segments by sections (detect hidden/unmapped executable blobs)
    pt_load_coverage = []
    for ph in pheaders:
        if ph["type"] != "PT_LOAD":
            continue
        p_start = ph["_offset"]
        p_end = p_start + ph["filesz"]
        covered_secs = [
            s["name"]
            for s in sections
            if s["type"] != "SHT_NOBITS" and s["size"] > 0 and s["_off"] >= p_start and (s["_off"] + s["size"]) <= p_end
        ]
        covered_bytes = sum(
            s["size"]
            for s in sections
            if s["type"] != "SHT_NOBITS" and s["size"] > 0 and s["_off"] >= p_start and (s["_off"] + s["size"]) <= p_end
        )
        pt_load_coverage.append({
            "ph_idx": ph["idx"],
            "flags": ph["flags"],
            "offset": ph["offset"],
            "filesz": ph["filesz"],
            "memsz": ph["memsz"],
            "covered_bytes": covered_bytes,
            "uncovered_bytes": ph["filesz"] - covered_bytes,
            "sections": covered_secs,
        })

    # Notes & .comment
    notes = []
    for s in sections:
        if s["type"] == "SHT_NOTE":
            nbytes = data[s["_off"] : s["_off"] + s["size"]]
            for n in parse_elf_notes(nbytes):
                n["section"] = s["name"]
                notes.append(n)

    comment_strings = []
    if ".comment" in sec_by_name:
        cs = sec_by_name[".comment"]
        raw_c = data[cs["_off"] : cs["_off"] + cs["size"]]
        comment_strings = [x.decode("utf-8", errors="replace") for x in raw_c.split(b"\x00") if x]

    # Dynamic section
    dynstr = b""
    if ".dynstr" in sec_by_name:
        ds = sec_by_name[".dynstr"]
        dynstr = data[ds["_off"] : ds["_off"] + ds["size"]]

    dynamic_entries = []
    dt_needed = []
    soname = None
    rpath = None
    runpath = None
    if ".dynamic" in sec_by_name:
        dyn = sec_by_name[".dynamic"]
        off = dyn["_off"]
        end = off + dyn["size"]
        while off + 16 <= end:
            d_tag, d_val = struct.unpack_from("<qQ", data, off)
            off += 16
            tag_name = DT_TAGS.get(d_tag, hex(d_tag))
            val_repr = hex(d_val)
            if d_tag == 1:
                sval = read_cstr(dynstr, d_val)
                dt_needed.append(sval)
                val_repr = sval
            elif d_tag == 14:
                soname = read_cstr(dynstr, d_val)
                val_repr = soname
            elif d_tag == 15:
                rpath = read_cstr(dynstr, d_val)
                val_repr = rpath
            elif d_tag == 29:
                runpath = read_cstr(dynstr, d_val)
                val_repr = runpath
            dynamic_entries.append({"tag": tag_name, "val": val_repr})
            if d_tag == 0:
                break

    # Helper to parse symbol table
    def parse_symtab(sym_sec_name: str, str_sec_name: str) -> list[dict]:
        if sym_sec_name not in sec_by_name:
            return []
        ss = sec_by_name[sym_sec_name]
        # Prefer sh_link for string table
        if 0 <= ss["link"] < len(sections):
            strs = sections[ss["link"]]
        elif str_sec_name in sec_by_name:
            strs = sec_by_name[str_sec_name]
        else:
            return []
        strtab = data[strs["_off"] : strs["_off"] + strs["size"]]
        entsize = ss["entsize"] or 24
        count = ss["size"] // entsize
        syms = []
        for i in range(count):
            st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from(
                "<IBBHQQ", data, ss["_off"] + i * entsize
            )
            name = read_cstr(strtab, st_name)
            bind = st_info >> 4
            stype = st_info & 0xF
            vis = st_other & 0x3
            sec_name = (
                "SHN_UNDEF" if st_shndx == 0
                else "SHN_ABS" if st_shndx == 0xFFF1
                else "SHN_COMMON" if st_shndx == 0xFFF2
                else sections[st_shndx]["name"] if st_shndx < len(sections)
                else hex(st_shndx)
            )
            syms.append({
                "idx": i,
                "name": name,
                "bind": STB_NAMES.get(bind, str(bind)),
                "type": STT_NAMES.get(stype, str(stype)),
                "vis": STV_NAMES.get(vis, str(vis)),
                "shndx": st_shndx,
                "section": sec_name,
                "value": hex(st_value),
                "size": st_size,
            })
        return syms

    dynsyms = parse_symtab(".dynsym", ".dynstr")
    symtab = parse_symtab(".symtab", ".strtab")

    imports = [s for s in dynsyms if s["shndx"] == 0 and s["name"]]
    exports = [s for s in dynsyms if s["shndx"] != 0 and s["name"]]

    # Parse .init_array / .fini_array pointers
    sym_by_addr = {}
    for s in symtab + dynsyms:
        if s["name"] and s["value"] != "0x0":
            sym_by_addr.setdefault(s["value"], s["name"])

    init_array = []
    if ".init_array" in sec_by_name:
        ia = sec_by_name[".init_array"]
        for off in range(ia["_off"], ia["_off"] + ia["size"], 8):
            ptr = struct.unpack_from("<Q", data, off)[0]
            h = hex(ptr)
            init_array.append({"addr": h, "symbol": sym_by_addr.get(h, "")})

    fini_array = []
    if ".fini_array" in sec_by_name:
        fa = sec_by_name[".fini_array"]
        for off in range(fa["_off"], fa["_off"] + fa["size"], 8):
            ptr = struct.unpack_from("<Q", data, off)[0]
            h = hex(ptr)
            fini_array.append({"addr": h, "symbol": sym_by_addr.get(h, "")})

    # Extract printable ASCII strings from .rodata and whole file
    str_re = re.compile(rb"[\x20-\x7e]{4,}")
    all_strings = []
    seen = set()
    for m in str_re.finditer(data):
        s = m.group().decode("ascii", errors="ignore")
        if s not in seen:
            seen.add(s)
            all_strings.append({"offset": hex(m.start()), "text": s})

    rodata_strings = []
    if ".rodata" in sec_by_name:
        ro = sec_by_name[".rodata"]
        ro_bytes = data[ro["_off"] : ro["_off"] + ro["size"]]
        seen_ro = set()
        for m in str_re.finditer(ro_bytes):
            s = m.group().decode("ascii", errors="ignore")
            if s not in seen_ro:
                seen_ro.add(s)
                rodata_strings.append({"offset": hex(ro["_off"] + m.start()), "text": s})

    # Clean private keys before serializing
    clean_pheaders = [{k: v for k, v in ph.items() if not k.startswith("_")} for ph in pheaders]
    clean_sections = [{k: v for k, v in s.items() if not k.startswith("_")} for s in sections]

    return {
        "file_size": len(data),
        "sha256": sha256_bytes(data),
        "md5": md5_bytes(data),
        "header": header,
        "interp": interp,
        "soname": soname,
        "rpath": rpath,
        "runpath": runpath,
        "dt_needed": dt_needed,
        "dynamic": dynamic_entries,
        "program_headers": clean_pheaders,
        "pt_load_coverage": pt_load_coverage,
        "sections": clean_sections,
        "notes": notes,
        "comment": comment_strings,
        "init_array": init_array,
        "fini_array": fini_array,
        "dynsym_count": len(dynsyms),
        "imports_count": len(imports),
        "exports_count": len(exports),
        "imports": imports,
        "exports": exports,
        "symtab_present": len(symtab) > 0,
        "symtab_count": len(symtab),
        "symtab_funcs": [s for s in symtab if s["type"] == "FUNC" and s["shndx"] != 0],
        "rodata_strings_count": len(rodata_strings),
        "all_strings_count": len(all_strings),
        "rodata_strings": rodata_strings,
        "all_strings": all_strings,
    }


def categorize_strings(strings: list[dict]) -> dict[str, list[str]]:
    categories = {
        "paths_blackbox_vendor_system": [],
        "urls_network_sockets": [],
        "commands_exec_shell": [],
        "plugins_thirdparty_pluginloader": [],
        "camera_pip_video": [],
        "display_hdmi_osd_graphics": [],
        "ui_theme_fonts_widgets": [],
        "duss_duml_plb1_ipc": [],
        "adb_usb_security_auth": [],
        "config_json_files": [],
    }

    patterns = {
        "paths_blackbox_vendor_system": re.compile(
            r"(/blackbox|/vendor|/system|/data/|/dev/|/proc/|/tmp/|/etc/|/run/|/storage|/mnt/|/sdcard)", re.I
        ),
        "urls_network_sockets": re.compile(
            r"(https?://|ws://|wss://|127\.0\.0\.1|0\.0\.0\.0|localhost|socket|tcp|udp|port|bind|listen|connect|http|dns|ip_addr|sock)", re.I
        ),
        "commands_exec_shell": re.compile(
            r"(/bin/sh|system\(|exec|popen|fork|kill|reboot|chmod|chown|mount|umount|getprop|setprop|thirdparty-pip-camera|busybox|su\b)", re.I
        ),
        "plugins_thirdparty_pluginloader": re.compile(
            r"(thirdparty|pluginloader|plugin|goggles[-_ ]?ui|goggles_ui|core/components|runtime\.plan|lifecycle|bulk|log[-_]tcp|font[-_]engine)", re.I
        ),
        "camera_pip_video": re.compile(
            r"(camera|pip\b|pip_|v4l|video|codec|h264|h265|hevc|rtsp|stream|frame|capture|preview|uvc|yuv|nv12|nv21)", re.I
        ),
        "display_hdmi_osd_graphics": re.compile(
            r"(display|external[-_ ]display|hdmi|screen|osd|surface|egl|gles|opengl|vulkan|drm|fb0|framebuffer|vsrg|vsrb|canvas|render|overlay|window|dji_glasses|glass)", re.I
        ),
        "ui_theme_fonts_widgets": re.compile(
            r"(theme|native[-_ ]ui|font|lvgl|lv_|imgui|menu|dialog|toast|button|slider|panel|widget|layout|icon|background_disconnect|wallpaper|color|style)", re.I
        ),
        "duss_duml_plb1_ipc": re.compile(
            r"(duss|duml|plb1|json[-_ ]?rpc|ipc|binder|dbus|dji_|mb_ctrl|routing|packet|channel|pipe|fifo|shm|eventfd)", re.I
        ),
        "adb_usb_security_auth": re.compile(
            r"(adb|usb|device\.access|permission|token|auth|license|ed25519|sha256|crypto|cert|sign|key|tee|selinux|root|privileged)", re.I
        ),
        "config_json_files": re.compile(
            r"(\.json|\.conf|\.plan|\.vsrg|\.vsrb|\.so\b|\.jpg|\.png|\.ttf|\.otf|\.bin|\.log)", re.I
        ),
    }

    for item in strings:
        t = item["text"]
        for cat, rx in patterns.items():
            if rx.search(t):
                categories[cat].append(t)

    return categories


def categorize_imports(imports: list[dict]) -> dict[str, list[str]]:
    cats = {
        "execution_process": [],
        "network_sockets": [],
        "filesystem_io": [],
        "dynamic_loading": [],
        "memory_mmap": [],
        "threading_sync": [],
        "android_logging_props": [],
        "graphics_ui_media": [],
        "crypto": [],
        "other": [],
    }
    exec_set = {
        "system", "popen", "pclose", "fork", "vfork", "execve", "execv", "execvp",
        "execl", "execlp", "execle", "posix_spawn", "posix_spawnp", "waitpid", "wait",
        "kill", "killpg", "raise", "setsid", "prctl", "_exit", "exit",
    }
    net_set = {
        "socket", "socketpair", "connect", "bind", "listen", "accept", "accept4",
        "send", "sendto", "sendmsg", "recv", "recvfrom", "recvmsg", "shutdown",
        "setsockopt", "getsockopt", "getsockname", "getpeername", "getaddrinfo",
        "freeaddrinfo", "inet_pton", "inet_ntop", "inet_addr", "htons", "htonl",
        "ntohs", "ntohl", "poll", "ppoll", "select", "epoll_create", "epoll_create1",
        "epoll_ctl", "epoll_wait",
    }
    fs_prefixes = (
        "open", "close", "read", "write", "pread", "pwrite", "lseek", "stat", "fstat",
        "lstat", "fstatat", "access", "faccessat", "unlink", "rename", "mkdir", "rmdir",
        "chmod", "fchmod", "chown", "fchown", "lchown", "symlink", "readlink", "link",
        "fopen", "fclose", "fread", "fwrite", "fgets", "fputs", "fprintf", "fseek", "ftell",
        "fflush", "ferror", "feof", "fileno", "fdopen", "opendir", "readdir", "closedir",
        "scandir", "realpath", "getcwd", "chdir", "fsync", "fdatasync", "ftruncate",
        "truncate", "flock", "fcntl", "ioctl", "dup", "dup2", "pipe", "pipe2", "mkstemp",
        "inotify_", "statvfs", "fstatvfs", "getxattr", "setxattr", "fgetxattr", "fsetxattr",
    )
    dl_set = {"dlopen", "dlsym", "dlclose", "dlerror", "dladdr", "dl_iterate_phdr"}
    mem_set = {"mmap", "munmap", "mprotect", "mremap", "msync", "madvise", "shm_open", "shm_unlink"}

    for sym in imports:
        n = sym["name"]
        base = n.split("@")[0]
        if base in exec_set:
            cats["execution_process"].append(n)
        elif base in net_set:
            cats["network_sockets"].append(n)
        elif base in dl_set:
            cats["dynamic_loading"].append(n)
        elif base in mem_set:
            cats["memory_mmap"].append(n)
        elif base.startswith("pthread_") or base in ("sem_init", "sem_wait", "sem_post", "sem_destroy", "futex", "sched_yield", "nanosleep", "usleep", "sleep", "clock_gettime", "eventfd"):
            cats["threading_sync"].append(n)
        elif base.startswith("__android_log") or base.startswith("__system_property") or base.startswith("ALooper") or base.startswith("ANative"):
            cats["android_logging_props"].append(n)
        elif base.startswith(("gl", "egl", "EGL", "GL", "FT_", "png_", "jpeg_", "cairo_", "sk_", "lv_")):
            cats["graphics_ui_media"].append(n)
        elif any(k in base for k in ("SHA", "EVP_", "AES_", "RSA_", "ED25519", "HMAC", "RAND_", "SSL_", "CRYPTO_")):
            cats["crypto"].append(n)
        elif base.startswith(fs_prefixes):
            cats["filesystem_io"].append(n)
        else:
            cats["other"].append(n)
    return cats


def main():
    print("=== [1] Parsing standard.thirdpartybundle (THIRDPARTYBND v1) ===")
    bundle_info = parse_and_extract_thirdpartybundle(BUNDLE_PATH, IPK_OUT_DIR)
    print(f"Bundle: {bundle_info['bundle_size']} B, SHA-256={bundle_info['bundle_sha256']}")
    print(f"Header: magic={bundle_info['magic']} v{bundle_info['version']} hdr={bundle_info['header_size']}B "
          f"entries={bundle_info['entry_count']} toc={bundle_info['toc_size']}B flags={bundle_info['flags']} "
          f"payload_base=0x{bundle_info['payload_base']:04x} payload_size={bundle_info['payload_size']}B")
    for e in bundle_info["entries"]:
        print(f"  [{e['idx']}] {e['name']} off=0x{e['abs_offset']:x} size={e['data_size']} "
              f"sha256_match={e['sha256_match']} sha256={e['sha256_actual'][:16]}...")

    target_ipk = IPK_OUT_DIR / TARGET_IPK_NAME
    if not target_ipk.exists():
        raise FileNotFoundError(f"Target IPK not found: {target_ipk}")

    print(f"\n=== [2] Unpacking {TARGET_IPK_NAME} (ar + tar.gz) ===")
    ar_members = parse_ar_archive(target_ipk.read_bytes())
    ar_dir = GOGGLES_UI_DIR / "ar"
    ar_dir.mkdir(parents=True, exist_ok=True)
    ar_summary = []
    control_records = []
    data_records = []
    control_texts = {}

    for m in ar_members:
        out_f = ar_dir / m["name"]
        out_f.write_bytes(m["bytes"])
        ar_summary.append({k: v for k, v in m.items() if k != "bytes"})
        print(f"  ar member: {m['name']} ({m['size']} B, sha256={m['sha256'][:16]}...)")
        if m["name"] == "control.tar.gz":
            control_records = safe_extract_tar_gz(m["bytes"], GOGGLES_UI_DIR / "control")
        elif m["name"] == "data.tar.gz":
            data_records = safe_extract_tar_gz(m["bytes"], GOGGLES_UI_DIR / "data")

    print(f"\n  control.tar.gz members ({len(control_records)}):")
    for r in control_records:
        print(f"    {r['type']:7s} {r['size']:8d} {r['rel_path']}")
        if r["type"] == "file" and "extracted_path" in r:
            control_texts[r["rel_path"]] = Path(r["extracted_path"]).read_text(encoding="utf-8", errors="replace")

    print(f"\n  data.tar.gz members ({len(data_records)}):")
    so_record = None
    for r in data_records:
        print(f"    {r['type']:7s} {r['size']:8d} {r['rel_path']}")
        if r["rel_path"].endswith("libgoggles_ui.so"):
            so_record = r

    if not so_record:
        raise FileNotFoundError("libgoggles_ui.so not found in data.tar.gz!")

    so_path = Path(so_record["extracted_path"])
    # Also copy directly to GOGGLES_UI_DIR/libgoggles_ui.so for convenience
    direct_so = GOGGLES_UI_DIR / "libgoggles_ui.so"
    so_bytes = so_path.read_bytes()
    direct_so.write_bytes(so_bytes)

    # Read small text/JSON config files inside data.tar.gz for context
    data_text_files = {}
    for r in data_records:
        if r["type"] == "file" and r["size"] < 16384 and r["rel_path"].endswith((".json", ".plan", ".conf", ".txt")):
            data_text_files[r["rel_path"]] = Path(r["extracted_path"]).read_text(encoding="utf-8", errors="replace")

    print(f"\n=== [3] Static ELF64 Analysis of libgoggles_ui.so ===")
    print(f"  Exact tar path: {so_record['tar_name']}")
    print(f"  Extracted path: {so_path}")
    print(f"  Size: {len(so_bytes)} B, SHA-256: {sha256_bytes(so_bytes)}")

    elf_info = parse_elf64_full(so_bytes)
    str_cats = categorize_strings(elf_info["rodata_strings"])
    all_str_cats = categorize_strings(elf_info["all_strings"])
    imp_cats = categorize_imports(elf_info["imports"])

    # Also quick header check on any other ELF in data.tar.gz (e.g., thirdparty-pip-camera)
    other_elfs = []
    for r in data_records:
        if r["type"] == "file" and r["rel_path"] != so_record["rel_path"]:
            p = Path(r["extracted_path"])
            b = p.read_bytes()
            if b[:4] == b"\x7fELF":
                e2 = parse_elf64_full(b)
                other_elfs.append({
                    "rel_path": r["rel_path"],
                    "size": len(b),
                    "sha256": sha256_bytes(b),
                    "e_type": e2["header"]["e_type"],
                    "e_machine": e2["header"]["e_machine"],
                    "interp": e2["interp"],
                    "dt_needed": e2["dt_needed"],
                    "imports_count": e2["imports_count"],
                    "exports_count": e2["exports_count"],
                    "symtab_present": e2["symtab_present"],
                    "symtab_funcs_count": len(e2["symtab_funcs"]),
                })

    full_report = {
        "bundle": bundle_info,
        "target_ipk": {
            "name": TARGET_IPK_NAME,
            "size": target_ipk.stat().st_size,
            "sha256": sha256_bytes(target_ipk.read_bytes()),
            "ar_members": ar_summary,
            "control_members": control_records,
            "control_texts": control_texts,
            "data_members": data_records,
            "data_text_files": data_text_files,
        },
        "libgoggles_ui": {
            "tar_name": so_record["tar_name"],
            "rel_path": so_record["rel_path"],
            "extracted_path": str(so_path),
            "direct_copy_path": str(direct_so),
            "elf": {k: v for k, v in elf_info.items() if k not in ("rodata_strings", "all_strings")},
            "import_categories": imp_cats,
            "rodata_string_categories": str_cats,
            "all_string_categories": all_str_cats,
            "rodata_strings_count": elf_info["rodata_strings_count"],
            "all_strings_count": elf_info["all_strings_count"],
        },
        "other_elfs_in_ipk": other_elfs,
    }

    out_json = GOGGLES_UI_DIR / "libgoggles_ui_analysis.json"
    out_json.write_text(json.dumps(full_report, indent=2, ensure_ascii=False), encoding="utf-8")

    # Dump full strings list separately for inspection
    (GOGGLES_UI_DIR / "libgoggles_ui_rodata_strings.txt").write_text(
        "\n".join(f"{x['offset']}: {x['text']}" for x in elf_info["rodata_strings"]),
        encoding="utf-8",
    )
    (GOGGLES_UI_DIR / "libgoggles_ui_all_strings.txt").write_text(
        "\n".join(f"{x['offset']}: {x['text']}" for x in elf_info["all_strings"]),
        encoding="utf-8",
    )

    print(f"\nELF Header: {elf_info['header']['class']} {elf_info['header']['endianness']} "
          f"{elf_info['header']['e_type']} {elf_info['header']['e_machine']} entry={elf_info['header']['e_entry']}")
    print(f"SONAME: {elf_info['soname']} | INTERP: {elf_info['interp']}")
    print(f"DT_NEEDED ({len(elf_info['dt_needed'])}): {elf_info['dt_needed']}")
    print(f"Notes: {elf_info['notes']}")
    print(f"Comment: {elf_info['comment']}")
    print(f"Sections: {len(elf_info['sections'])} | Program Headers: {len(elf_info['program_headers'])}")
    print(f"Imports: {elf_info['imports_count']} | Exports: {elf_info['exports_count']} | "
          f".symtab present={elf_info['symtab_present']} ({elf_info['symtab_count']} syms, {len(elf_info['symtab_funcs'])} funcs)")
    print(f"Strings: .rodata={elf_info['rodata_strings_count']}, all={elf_info['all_strings_count']}")
    print(f"Saved JSON: {out_json}")


if __name__ == "__main__":
    main()

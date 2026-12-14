"""Offline G3 stock RX map. See docs/temas/DSP_RX_DISASM.md.

python -I framework/sdr/dsp_re/rx_map.py [--trace]
The printed offsets are evidence for one image, not a generic CEVA decoder.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SCRATCH = ROOT / "captures/scratch/mintest"
SHA = "f38f23291510c2852036e8ec47c0837d250a4da32f50e5d80caf88ce39fb1a6a"
PM_END = 0x2B980
# PM of the first parcel of each observed diagnostic bundle, keyed by DM.
DIAGNOSTICS = {
    0x405C: [0x12B96, 0x131BE, 0x136DE],
    0x4084: [0x1691E],
    0x40B4: [0x16B2E],
    0x40EC: [0x16C32],
    0x4120: [],
    0x4210: [0x1A02C],
    0x4554: [0x232EA],
    0x4564: [0x235C6],
    0x4590: [0x238EC],
    0x49A8: [0x274C4, 0x275CA],
    0x49C8: [0x27C08],
    0x49E8: [],
    0x4A10: [],
    0x4A34: [],
    0x4A80: [0x27FF4],
}


def file_offset(pc):
    """Only the consecutive low PM pages, not the separate 0x73340000 page."""
    if pc & 1 or not 0 <= pc < PM_END:
        raise ValueError(f"Invalid low PM parcel {pc:#x}")
    return (pc ^ 14) + 32 * (1 + pc // 4096)


def unpack_image(data):
    if hashlib.sha256(data).hexdigest() != SHA:
        raise ValueError("Unexpected SHA-256, refusing to assume stock layout")
    dm = {}
    pc = offset = 0
    while offset < len(data) - 32:
        kind, size, base = struct.unpack_from("<III", data, offset)
        if offset == 0x1020:
            # Infer this missing header from its neighbours, preserving PM addresses.
            kind, size, base = 1, 4096, 4096
        if not 0 < size <= 4096 or offset + 32 + size > len(data):
            raise ValueError(f"Invalid page at {offset:#x}")
        if kind == 1 and base < PM_END:
            if base != pc or file_offset(pc) != offset + 32 + 14:
                raise ValueError(f"Unexpected PM header at {offset:#x}")
            pc += size
        elif kind == 2:
            dm.update((base + i, offset + 32 + i) for i in range(size))
        offset += 32 + size
    if pc != PM_END or offset != len(data) - 32:
        raise ValueError("Incomplete image")
    pm = [struct.unpack_from("<H", data, file_offset(i))[0] for i in range(0, pc, 2)]
    return pm, dm


def address(pm, ext, op):
    """Reconstruct an address from a previously identified extension and LS pair."""
    high = ((pm[ext] & 0xF) << 16) | pm[ext + 1]
    return (high << 12) | ((pm[op] & 1) << 11) | (pm[op + 1] >> 5)


def references(pm):
    # Only accept observed layouts. Never pair across an arbitrary window.
    for i in range(len(pm) - 3):
        if pm[i] == 0xF807 and pm[i + 1] == 0x3200:
            j = i + (4 if pm[i + 2:i + 4] == [0xDB67, 0x2C5F] else 2)
            if pm[j] == 0xF3B4:
                yield 2 * i, address(pm, i, j), pm[j + 1] & 31
        if pm[i:i + 4] != [0xF800, 0, 0xF800, 4]:
            continue
        if pm[i + 4:i + 6] == [0xDAA0, 0xA401]:
            j = i + 6
        elif pm[i + 4] == 0xF800 and pm[i + 6:i + 8] == [0xDB70, 0x723F]:
            j = i + 8
        else:
            continue
        if pm[j] in (0xF3B4, 0xF3B5):
            yield 2 * i, address(pm, i + 2, j), pm[j + 1] & 31


def trace(pm):
    # Use the repository's simulator only. Keep its temp files in ignored scratch.
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from asm_oracle import OracleT32

    tempfile.tempdir = str(SCRATCH)
    oracle = OracleT32(cpu="CEVA-XC4500", loadaddr=0)
    rows = {pc: text for pc, _, text in oracle.disasm_parcels(pm)}
    checks = {
        0x40: "SQ.brr{t} 0x5E4", 0x60: "SQ.brr{t} 0x5E8",
        0x5E4: "SQ.reti", 0x5E8: "SQ.retn", 0x20E34: "SQ.bkrep #0x2,0x20EDC",
        0x20E42: "SC.mov g6,r0", 0x20EDC: "SC.addsps #0x6",
        0x13244: "0x23244", 0x13270: "0x23244", 0x27A06: "0x273A8",
        0x29FAA: "a9,#0xC453", 0x29FF0: "SC.adds r1,#0x20,g5",
        0xDD08: "0x73200000,g5", 0xDF74: "0x73200000,r4",
        0xDE1C: "0x73200000,g7", 0xE3B2: "0x73200000,g7",
        0x20E74: "0x130C6", 0x20EC6: "0x130C6", 0x13768: "0x23244",
        0x29FC6: "0x2A256", 0x29FFE: "0x72F0", 0x2A104: "0xDE06",
        0x2A1E6: "0xE39E", 0xDE3A: "0xDCD2", 0xE3CE: "0xDF46",
        0xDE30: "g7,#0x126,r0", 0xDE36: "g5,#0x18,r1",
        0xE3C6: "g7,#0x14,r0", 0xE3CA: "g5,#0x18,r1",
        0x1F5BE: "0x1C680,s2", 0x1F5D2: "g7,#0xA8,r4",
        0x1F5D6: "s2,#0x3CE8,r0", 0x1F684: "s2,#0x4FAC,g6",
        0x1F6AC: "0x20E10", 0x20E8A: "(r4)+#0xFFFFFF94,r0",
        0x20EE2: "s3,#0x4004,s3", 0x20EE8: "s2,#0x4004,s2",
        0x1E952: "0x17CEA", 0x17F52: "VA.vmpyxp{8op,conj}",
        0x17F9C: "SQ.bkrep lci0,0x17FEC", 0x17FE0: "VA.vmacx{8op,conj}",
        0x180FA: "0x236FC", 0x1814E: "LS0.st{dw} a1,(r0)",
    }
    for addr, sites in DIAGNOSTICS.items():
        for pc in sites:
            checks[pc] = f"SC.mov #0x{addr:X},r0"
    for pc, expected in checks.items():
        if expected not in rows.get(pc, ""):
            raise ValueError(f"Unexpected TRACE32 row at {pc:#x}")
        print(f"PM {pc:#07x} file {file_offset(pc):#07x} {rows[pc]}")
    print("TRACE32 checks:", len(checks), "undef rows:", sum("undef" in s for s in rows.values()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=SCRATCH / "dsp_plain_real.bin")
    parser.add_argument("--trace", action="store_true", help="also verify selected TRACE32 SIM rows")
    args = parser.parse_args()
    try:
        data = args.bin.read_bytes()
        pm, dm = unpack_image(data)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    refs = list(references(pm))
    for addr, expected in {**DIAGNOSTICS, 0x4B6C: [0x29FC6],
                           0x73200000: [0xDD08, 0xDE20, 0xDF74, 0xE3B6]}.items():
        hits = [(pc, field) for pc, value, field in refs if value == addr]
        if [pc for pc, _ in hits] != expected:
            raise ValueError(f"Unexpected references for {addr:#x}: {hits}")
        where = f"file {dm[addr]:#07x}" if addr in dm else "shared RAM"
        print(f"{addr:#010x} {where} PM / low5:",
              ", ".join(f"{pc:#07x}/{field}" for pc, field in hits) or "no pattern")
    if args.trace:
        trace(pm)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""lk_check_patch.py -- verifica que los bytes de parche propuestos decodifican a la instruccion
esperada (Thumb), sin tocar hardware ni el binario. Comprueba el bypass de verify de la LK.
"""
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

cases = [
    ("A  epilogo se_verify_image 0x6110b20c", 0x6110b20c, b"\x28\x46", b"\x00\x20"),
    ("B1 gate firma 0x6110b1b8 (beq->b 0x6110b12a)", 0x6110b1b8, b"\xb7\xd0", b"\xb7\xe7"),
    ("B2 gate checksum 0x6110b200 (cbz->b)",  0x6110b200, b"\x20\xb1", b"\x04\xe0"),
]
for name, addr, orig, new in cases:
    do = next(md.disasm(orig, addr))
    dn = next(md.disasm(new, addr))
    print(f"{name}")
    print(f"   orig {orig.hex()} @ {addr:#x}: {do.mnemonic} {do.op_str}")
    print(f"   new  {new.hex()} @ {addr:#x}: {dn.mnemonic} {dn.op_str}")

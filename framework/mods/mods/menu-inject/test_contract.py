#!/usr/bin/env python3
"""Host test for menu-inject's PLFC1 feature contract (menu-inject.conf).

Validates that the contract is well-formed PLFC1, declares the stock EW ABI
anchor (CoreRoot_InvalidateArea) byte-identical to the observed value, and
covers every stock-EW symbol menu_inject.c resolves on Goggles 3, each
attributed to the correct owning library.

Drift detector: the required symbol set is derived from menu_inject.c itself
(its g_resolve() calls), so adding a resolved symbol without updating the
contract -- or vice versa -- fails this test.

This is a pure text check; it needs no device, no NDK and no ThirdParty. It does
NOT prove the symbols are exported at runtime (that is menu_inject.c's
dlsym + mi_check_symbols/mi_check_build_id/mi_check_slots, verified by static
RE in docs/temas/OPENDJI_FRENTE2_MENU_INJECT.md). Run:

    python3 framework/mods/mods/menu-inject/test_contract.py
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CONF = os.path.join(HERE, "menu-inject.conf")
SRC = os.path.join(HERE, "menu_inject.c")

# Owning library per stock-EW symbol. Provenance:
#   libew_gls.so            -> OPENDJI_FRENTE2_MENU_INJECT.md H6/H8 (dynsym +
#                              R_AARCH64_ABS64 relocs); VAs in menu_inject.c
#                              MI_TARGETS.
#   libewrte_gfx_soft.11.00 -> OPENDJI_FRENTE2_MENU_INJECT.md Fuentes line 24
#                              (EwNewStringAnsi is a DT_NEEDED dep of
#                              libew_gls.so, exported by the EW runtime).
OWNER = {
    "MxBindableAbstractMenu_Reload":       "libew_gls.so",
    "MxBindableAbstractMenu_Dismiss":      "libew_gls.so",
    "MxBindableMenu_Postreload":           "libew_gls.so",
    "__vmt_DuThemedControlsMainMenu":      "libew_gls.so",
    "__vmt_MxBindableMenuItemData":        "libew_gls.so",
    "__vmt_MxBindableMenuItemActionValue": "libew_gls.so",
    "EwNewStringAnsi":                     "libewrte_gfx_soft.11.00.so",
    "EwNewObjectIndirect":                 "libewrte_gfx_soft.11.00.so",
    "EwShareString":                       "libewrte_gfx_soft.11.00.so",
}

# Resolved by menu_inject.c but NOT a G3 dependency, so intentionally absent
# from this (zv902/G3) contract:
#   pthread_create, pthread_detach, dladdr -> bionic libc, always present.
#   CoreVerticalList_OnSetNoOfItems        -> N3 0900 legacy path only; G3 strict
#       mode never calls it (type-confusion finding, OPENDJI_FRENTE2 line 126).
NON_G3 = {
    "pthread_create",
    "pthread_detach",
    "dladdr",
    "CoreVerticalList_OnSetNoOfItems",
}

# EW bitmap-ABI anchor. Observed in RE: goggles-ui.conf line 3 (zv902), the
# stock CoreRoot_InvalidateArea prologue.
SIG_LIB = "libew_gls.so"
SIG_SYM = "CoreRoot_InvalidateArea"
SIG_BYTES = ("ff0302d1fc6f02a9fa6703a9f85f04a9f65705a9f44f06a9fd7b07a9f"
             "dc30191f40302aafb0300aa685b41b9f50301aa1f0500718b010054")


def fail(msg):
    sys.stderr.write("test_contract: FAIL — %s\n" % msg)
    sys.exit(1)


def parse_conf():
    if not os.path.isfile(CONF):
        fail("contract not found: %s" % CONF)
    fmt = None
    sig = None
    exports = {}
    with open(CONF, "r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            if line.startswith("format="):
                fmt = line.split("=", 1)[1].strip()
                continue
            parts = [p.strip() for p in line.split("|")]
            if parts[0] == "signature" and len(parts) == 4:
                if sig is not None:
                    fail("more than one signature| line")
                sig = (parts[1], parts[2], parts[3].lower())
            elif parts[0] == "export" and len(parts) == 3:
                if parts[2] in exports:
                    fail("duplicate export for %s" % parts[2])
                exports[parts[2]] = parts[1]
            elif parts[0] == "relocation":
                # menu-inject has no link-time relocations against the EW libs
                # (it resolves everything by dlsym); a relocation line would be
                # unexpected but is tolerated as documentation.
                continue
            else:
                fail("unrecognized PLFC1 line: %r" % line)
    return fmt, sig, exports


def resolved_symbols():
    """Stock/libc symbol names menu_inject.c resolves via g_resolve(0, "X")."""
    if not os.path.isfile(SRC):
        fail("source not found: %s" % SRC)
    with open(SRC, "r", encoding="utf-8") as fh:
        src = fh.read()
    return set(re.findall(r'g_resolve\(\(void \*\)0,\s*"([^"]+)"\)', src))


def main():
    fmt, sig, exports = parse_conf()

    if fmt != "PLFC1":
        fail("format line must be 'format=PLFC1', got %r" % fmt)

    # 1. ABI anchor present and byte-identical to the observed stock signature.
    if sig is None:
        fail("missing signature| line (EW ABI anchor)")
    if sig[0] != SIG_LIB or sig[1] != SIG_SYM:
        fail("signature targets %s/%s, expected %s/%s"
             % (sig[0], sig[1], SIG_LIB, SIG_SYM))
    if sig[2] != SIG_BYTES:
        fail("signature bytes differ from the observed stock anchor\n"
             "  conf: %s\n  want: %s" % (sig[2], SIG_BYTES))

    # 2. Drift detection: every G3-relevant symbol the code resolves must be
    #    declared by the contract.
    resolved = resolved_symbols()
    needed = {s for s in resolved if s not in NON_G3}
    missing = needed - set(exports)
    if missing:
        fail("contract misses symbols the code resolves: %s" % sorted(missing))

    # 3. Each symbol is attributed to the correct owning library.
    for sym, lib in OWNER.items():
        if sym not in exports:
            fail("contract missing export for %s" % sym)
        if exports[sym] != lib:
            fail("%s attributed to %s, expected %s"
                 % (sym, exports[sym], lib))

    # 4. No exports beyond the RE-derived set (catches stale/extra lines).
    extra = set(exports) - set(OWNER)
    if extra:
        fail("contract declares symbols not in the RE-derived set: %s"
             % sorted(extra))

    # 5. Sanity: the resolved set and the contract agree exactly.
    if needed != set(exports):
        fail("resolved-vs-contract mismatch\n  code-only: %s\n  conf-only: %s"
             % (sorted(needed - set(exports)), sorted(set(exports) - needed)))

    sys.stdout.write(
        "test_contract: OK (PLFC1 format, ABI anchor %s, %d exports, "
        "ownership + code<->contract drift check)\n" % (SIG_SYM, len(exports)))
    return 0


if __name__ == "__main__":
    sys.exit(main())

"""Who reads an AI's target? Lists game functions that reach a UTargetingComponent through
ACyberneticController (+0x428) and touch one of its fields, or call one of the target getters.
Backs the "who reads it" claims in docs/stock-ai/targeting.md. Read only.

Usage: python -I targeting_readers.py [--field TrackedTarget,LastKnownEnemyPosition,...] [--pos]
  (run with tools/pyvenv; env RON_EXE overrides the exe path)
  --field   only these fields (default: all below)
  --pos     also mark functions that read an actor's world position (Actor+0x1A8, Component+0x260)
Each line names the function and, if it sits in a vtable, "Class[slot]".
The register tracking is linear (no control flow), so it can miss reads; it does not invent them
unless +0x428 is a different class's field. Confirm a hit with: python -I pe.py dis <rva>
"""
import os
import struct
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
import capstone  # noqa: E402
import pe  # noqa: E402

LO, HI = 0x4700000, 0x5100000  # the game module's code
TC_OFFSET = 0x428
FIELDS = {
    0x230: "CharactersSeen", 0x288: "KnownFriendlies", 0x298: "KnownNeutrals", 0x2A8: "KnownEnemies",
    0x2B8: "LastKnownTargetPosition", 0x2D0: "LastKnownTargetPositionInLOS",
    0x2E8: "LastSeenKnownTargetFrom", 0x300: "LastKnownEnemyPosition",
    0x330: "TimeSinceLastSeenTarget", 0x334: "TimeSinceLastSeenEnemy",
    0x398: "bCanSeeTarget(bits)", 0x3E0: "TrackedTarget", 0x3E8: "LastTrackedTarget",
    0x3F0: "LastKnownEnemy", 0x598: "AllKnownCharacters", 0x5B0: "NearestThreat",
    0x5B8: "NearestExtremeThreat", 0x118: "HeadTrackingLocation", 0x420: "LatestNoiseLocation",
}
GETTERS = {0x4B50FB0: "call GetTrackedTarget", 0x4B4FC80: "call GetLastTrackedTarget"}


def candidates(img):
    """Functions that mention disp32 0x428 or call a getter."""
    _n, tva, vs, raw, rs = img.sec(".text")
    blob = img.data[raw:raw + min(vs, rs)]
    out = set()
    needle = struct.pack("<I", TC_OFFSET)
    i = blob.find(needle, LO - tva)
    while 0 <= i < HI - tva:
        if img.entry(tva + i):
            out.add(img.primary(tva + i))
        i = blob.find(needle, i + 1)
    for target in GETTERS:
        for site in img.xref(target):
            if LO <= site < HI and img.entry(site):
                out.add(img.primary(site))
    return sorted(out)


def scan(img, start):
    """((rva, text) hits, reads an actor position) for one function."""
    x86 = capstone.x86
    holders, actors, hits, reads_pos = set(), set(), [], False
    for ins in img.insns(start):
        ops = ins.operands
        if ins.mnemonic in ("call", "jmp") and ops and ops[0].type == x86.X86_OP_IMM:
            if ops[0].imm in GETTERS:
                hits.append((ins.address, GETTERS[ops[0].imm]))
        for op in ops:
            if op.type == x86.X86_OP_MEM and op.mem.base:
                base = ins.reg_name(op.mem.base)
                if base in holders and op.mem.disp in FIELDS:
                    # capstone does not flag SSE stores as writes, so a mov* into memory counts too
                    stores = op is ops[0] and ins.mnemonic.startswith("mov") and len(ops) > 1
                    wrote = " (WRITE)" if stores or op.access & capstone.CS_AC_WRITE else ""
                    hits.append((ins.address, FIELDS[op.mem.disp] + wrote))
                if base in actors and op.mem.disp in (0x260, 0x268, 0x270):
                    reads_pos = True
        if ops and ops[0].type == x86.X86_OP_REG and len(ops) > 1:
            dst = ins.reg_name(ops[0].reg)
            src = ops[1]
            is_tc = ins.mnemonic == "mov" and (
                (src.type == x86.X86_OP_MEM and src.mem.disp == TC_OFFSET and src.mem.base
                 and ins.reg_name(src.mem.base) not in ("rsp", "rip"))
                or (src.type == x86.X86_OP_REG and ins.reg_name(src.reg) in holders))
            is_root = ins.mnemonic == "mov" and src.type == x86.X86_OP_MEM and src.mem.disp == 0x1A8
            if ins.mnemonic not in ("cmp", "test"):
                holders.discard(dst)
                actors.discard(dst)
                if is_tc:
                    holders.add(dst)
                if is_root:
                    actors.add(dst)
        if ins.mnemonic == "call":
            volatile = {"rax", "rcx", "rdx", "r8", "r9", "r10", "r11"}
            holders -= volatile
            actors -= volatile
    return hits, reads_pos


def owner(img, rva):
    """'Class[slot]' for a function that sits in a vtable, else ''."""
    bases = {}
    for name, (base, _sup) in img.vtables.items():
        bases.setdefault(base, []).append(name)
    out = []
    for d in img.data_refs(rva):
        below = [b for b in bases if b <= d]
        if not below or d - max(below) > 0x1400:
            continue
        b = max(below)
        out.append(f"{bases[b][0]}[{(d - b) // 8}]")
    return ", ".join(out[:3]) + (f" +{len(out) - 3}" if len(out) > 3 else "")


def main():
    args = sys.argv[1:]
    wanted = None
    if "--field" in args:
        wanted = set(args[args.index("--field") + 1].split(","))
    show_pos = "--pos" in args
    img = pe.Image()
    total = 0
    for start in candidates(img):
        hits, reads_pos = scan(img, start)
        if wanted:
            hits = [h for h in hits
                    if h[1].replace(" (WRITE)", "").replace("call Get", "") in wanted or h[1] in wanted]
        if not hits:
            continue
        total += 1
        names = {}
        for rva, text in hits:
            names.setdefault(text, []).append(rva)
        mark = "  [reads an actor position]" if show_pos and reads_pos else ""
        print(f"{start:X} {img.name(start)} {owner(img, start)}{mark}")
        for text, rvas in sorted(names.items()):
            print(f"    {text:34} {', '.join(f'{r:X}' for r in rvas[:8])}{' ...' if len(rvas) > 8 else ''}")
    print(f"{total} functions")


if __name__ == "__main__":
    main()

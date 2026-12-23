"""Every native source of an AI hearing event, with the tag, loudness and range it passes (static).

Usage (tools/pyvenv python; env RON_EXE overrides the exe path):
    python -I noise_tags.py            table of all call sites
    python -I noise_tags.py --check    also exit 1 unless the funnel claim holds: the only callers of
                                       FAINoiseEvent::Compile (4759D10) are the ones listed in FUNNEL

ReportNoiseEvent (native, 47608C0): rcx world, rdx &location, xmm2 loudness, r9 instigator,
[rsp+20] max range, [rsp+28] FName tag. A "[...]" tag is a field read at run time (grenade
DetonationTag +0xD08, ThrownTag +0xD10, BounceTag +0xD18). Where a function picks between tags at
run time only one row shows: 49A6570 is Gunshot or SuppressedGunshot, and the one call in
PlayDoorSound (49D82E0) also emits MoveDoor and KickDoor. Read such a caller with pe.py dis.
Blueprint callers are not covered: run pakscan for ReportNoiseEvent / MakeNoise. No native code
calls AActor::MakeNoise (only its exec thunk and PawnMakeNoise read the noise delegate 8D93DB0).
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import capstone  # noqa: E402
import pe  # noqa: E402
import name_users as nu  # noqa: E402

REPORT = 0x47608C0
COMPILE = 0x4759D10
# native ReportNoiseEvent, its exec thunk (Blueprint), and two engine paths (MakeNoise)
FUNNEL = {0x47608C0, 0x47668D0, 0x475C0B0, 0x47601C0}
FNAME_CTORS = {0xC93CD0, 0xC93E40}
X = capstone.x86


def rip(i):
    for op in i.operands:
        if op.type == X.X86_OP_MEM and op.mem.base == X.X86_REG_RIP:
            return i.address + i.size + op.mem.disp
    return None


def literal(img, rva):
    """NUL terminated ANSI or UTF-16 literal at rva."""
    b = img.bytes(rva, 128)
    if len(b) > 2 and b[1] != 0:
        return b.split(b"\0")[0].decode("ascii", "replace")
    end = next((i for i in range(0, len(b) - 1, 2) if b[i] == 0 and b[i + 1] == 0), 0)
    return b[:end].decode("utf-16-le", "replace") or None


def local_fname(img, ins, k):
    """Literal given to the last FName constructor call before ins[k]."""
    for j in range(k - 1, max(k - 40, -1), -1):
        i = ins[j]
        if i.mnemonic == "call" and i.operands[0].type == X.X86_OP_IMM and i.operands[0].imm in FNAME_CTORS:
            for q in range(j - 1, max(j - 60, -1), -1):
                a = ins[q]
                if a.mnemonic == "lea" and a.reg_name(a.operands[0].reg) == "rdx" and rip(a) is not None:
                    return literal(img, rip(a))
            return None
    return None


def fname_of_global(img, g):
    """String a static initialiser puts into the FName (or FString) global g, or None."""
    for h in img.xref(g):
        if img.bytes(h - 3, 3) != b"\x48\x8d\x0d":
            continue
        for at in range(h - 3 - 24, h - 3 + 24):
            t = nu.rip_target(img, at, b"\x48\x8d\x15")
            if t is not None and img.section_of(t) == ".rdata":
                return literal(img, t)
    return None


def const_f32(img, rva):
    b = img.bytes(rva, 4)
    return struct.unpack("<f", b)[0] if len(b) == 4 else None


def canon(r):
    t = {"eax": "rax", "ebx": "rbx", "ecx": "rcx", "edx": "rdx", "esi": "rsi", "edi": "rdi", "ebp": "rbp"}
    if r in t:
        return t[r]
    if r.startswith("r") and r.endswith("d") and r[1:-1].isdigit():
        return r[:-1]
    return r


def value_source(img, ins, k, reg):
    """(index, instruction) that last wrote reg before ins[k]; (None, call) if a call clobbered it."""
    want = canon(reg)
    for j in range(k - 1, -1, -1):
        i = ins[j]
        if i.mnemonic == "call" and want in ("rax", "rcx", "rdx", "r8", "r9", "r10", "r11", "xmm2"):
            return None, i
        if not i.operands or i.operands[0].type != X.X86_OP_REG:
            continue
        if canon(i.reg_name(i.operands[0].reg)) != want or i.mnemonic in ("cmp", "test", "comiss"):
            continue
        return j, i
    return None, None


def describe(img, ins, k, operand_index=1, depth=0):
    """(text, global rva) for the source operand of ins[k]."""
    i = ins[k]
    op = i.operands[operand_index]
    if op.type == X.X86_OP_IMM:
        return str(op.imm), None
    if op.type == X.X86_OP_MEM:
        t = rip(i)
        if t is not None:
            if img.section_of(t) == ".rdata" and i.mnemonic.endswith("ss"):
                return f"{const_f32(img, t):g}", t
            return f"global {t:X}", t
        return "[" + i.op_str.split("[", 1)[1], None
    reg = i.reg_name(op.reg)
    if depth > 3:
        return reg, None
    j, src = value_source(img, ins, k, reg)
    if j is None:
        return reg, None
    if src.mnemonic.startswith("xor"):
        return "0", None
    if len(src.operands) < 2:
        return reg, None
    return describe(img, ins, j, 1, depth + 1)


def tag_load_index(img, ins, k):
    """Index of the instruction that loaded the register later stored as the tag argument."""
    for j in range(k - 1, max(k - 60, -1), -1):
        i = ins[j]
        if (len(i.operands) == 2 and i.operands[0].type == X.X86_OP_MEM and i.operands[0].mem.base == X.X86_REG_RSP
                and i.operands[0].mem.disp == 0x28 and i.operands[1].type == X.X86_OP_REG):
            src = value_source(img, ins, j, i.reg_name(i.operands[1].reg))[0]
            return k if src is None else src
    return k


def args_at(img, ins, k):
    """(loudness, range, tag, tag global) for the call at ins[k]."""
    loud = rng = tag = "?"
    g = None
    j, src = value_source(img, ins, k, "xmm2")
    if j is not None and len(src.operands) > 1:
        loud = describe(img, ins, j)[0]
    for j in range(k - 1, max(k - 60, -1), -1):
        i = ins[j]
        if len(i.operands) == 2 and i.operands[0].type == X.X86_OP_MEM and i.operands[0].mem.base == X.X86_REG_RSP:
            d = i.operands[0].mem.disp
            if d == 0x20 and rng == "?":
                rng = describe(img, ins, j)[0]
            if d == 0x28 and tag == "?":
                tag, g = describe(img, ins, j)
        if tag != "?" and rng != "?":
            break
    return loud, rng, tag, g


def main():
    img = pe.Image()
    sites = [(at, who) for kind, at, who in nu.callers(img, REPORT) if kind != "vslot"]
    cache = {}
    print(f"{'call':>8} {'in':>8} {'tag':24} {'loud':>10} {'range':>14}  function")
    for at, who in sorted(sites):
        ins = list(img.insns(who))
        k = next((n for n, i in enumerate(ins) if i.address == at), None)
        if k is None:
            print(f"{at:8X} {who:8X} (not reached by linear disassembly)")
            continue
        loud, rng, tag, g = args_at(img, ins, k)
        if g is not None:
            if g not in cache:
                cache[g] = fname_of_global(img, g)
            tag = cache[g] if cache[g] is not None else tag
        if tag == "[rax]":
            tag = local_fname(img, ins, tag_load_index(img, ins, k)) or tag
        print(f"{at:8X} {who:8X} {tag:24} {loud:>10} {rng:>14}  {img.name(who)}")
    got = {who for kind, _at, who in nu.callers(img, COMPILE) if kind != "vslot"}
    print("FAINoiseEvent::Compile callers: " + " ".join(f"{w:X}" for w in sorted(got)))
    if "--check" in sys.argv and got != FUNNEL:
        print("FAIL: funnel callers changed")
        sys.exit(1)


if __name__ == "__main__":
    main()

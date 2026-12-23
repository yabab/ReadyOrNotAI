"""Re-check the static facts docs/stock-ai/targeting.md marks C: vtable slots, caller sets,
constants and key instructions in the exe. Each check has the id the document names.
Exits 1 if any check fails. Read only. Run it after a game update, before trusting the document.

Usage: tools/pyvenv/Scripts/python.exe -I scripts/research/targeting_claims.py [ID-prefix ...]
  no argument runs everything; "T5" runs the checks whose id starts with T5
  env RON_EXE overrides the exe (default research/bin/ron.exe); uses research/disasm/vtables.tsv
"""
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.append(HERE)
sys.dont_write_bytecode = True
import pe  # noqa: E402
import targeting_readers as readers  # noqa: E402

IMG = None
CHECKS = []


def check(ident, what):
    def add(fn):
        CHECKS.append((ident, what, fn))
        return fn
    return add


def text(rva):
    """The function at rva as one string of 'mnemonic operands' lines."""
    return "\n".join(re.sub(r"\s+", " ", f"{i.mnemonic} {i.op_str}") for i in IMG.insns(rva))


def has(rva, *patterns):
    body = text(rva)
    missing = [p for p in patterns if not re.search(p, body)]
    return (not missing), (f"missing in {rva:X}: {missing}" if missing else f"{rva:X}")


def refs(rva, target):
    """Whether the function at rva has a rip-relative operand pointing at target."""
    for i in IMG.insns(rva):
        for op in i.operands:
            if (op.type == readers.capstone.x86.X86_OP_MEM and op.mem.base == readers.capstone.x86.X86_REG_RIP
                    and i.address + i.size + op.mem.disp == target):
                return True, ""
    return False, f"{rva:X} does not reference {target:X}"


def all_of(results):
    bad = [d for ok, d in results if not ok]
    return (not bad), "; ".join(bad)


def slot(cls, index):
    rva, _ = IMG.vtables[cls]
    return IMG.u64(rva + index * 8) - IMG.base


def slots(index, expected):
    got = {c: slot(c, index) for c in expected}
    bad = {c: f"{v:X}" for c, v in got.items() if v != expected[c]}
    return (not bad), (f"slot {index}: {bad}" if bad else "")


def callers(target):
    return {IMG.primary(h) for h in IMG.xref(target) if IMG.entry(h)}


def callers_are(target, expected):
    got = callers(target)
    ok = got == set(expected)
    return ok, "" if ok else f"callers of {target:X}: {sorted(f'{x:X}' for x in got)}"


def flt(rva, value):
    got = struct.unpack("<f", IMG.bytes(rva, 4))[0]
    return abs(got - value) < 1e-6, f"float at {rva:X} is {got}, not {value}"


def controllers(base, suspect, swat, civilian):
    return {"ACyberneticController": base, "ASuspectController": suspect,
            "ASWATController": swat, "ACivilianController": civilian}


# ---- how a target is stored and chosen ----

@check("T1", "GetTrackedTarget is TargetingComponent(+0x428)->TrackedTarget(+0x3E0); Last... is +0x3E8")
def _():
    return all_of([has(0x4B50FB0, r"\[rcx \+ 0x428\]", r"\[rax \+ 0x3e0\]"),
                   has(0x4B4FC80, r"\[rcx \+ 0x428\]", r"\[rax \+ 0x3e8\]")])


@check("T2", "UTargetingComponent's tick (vtable slot 120) writes TrackedTarget and both last-known positions")
def _():
    return all_of([slots(120, {"UTargetingComponent": 0x4C23010}),
                   has(0x4C23010, r"mov qword ptr \[rdi \+ 0x3e0\]", r"movups xmmword ptr \[rdi \+ 0x2b8\]",
                       r"movups xmmword ptr \[rdi \+ 0x300\]")])


@check("T3", "CanCharacterBeSeen: CharactersSeen(+0x230) against reaction time (+0x9B0), else DamagedBy(+0x570) under 0.5 s")
def _():
    return all_of([has(0x4BFAEF0, r"\+ 0x230\]", r"\+ 0x570\]", r"\+ 0x9b0\]"),
                   refs(0x4BFAEF0, 0x6479A40), flt(0x6479A40, 0.5)])


@check("T4", "who calls CanCharacterBeSeen")
def _():
    return callers_are(0x4BFAEF0, [0x4960450, 0x4BF17F0, 0x4BF1C80, 0x4C23010, 0x4C2CE30,
                                   0x4D08F50, 0x4D11C00, 0x4D15A90, 0x4D53400, 0x4DD0B00])


@check("T4b", "the tick also has an inlined copy of that test (4BF1540), so detouring 4BFAEF0 misses it")
def _():
    return all_of([has(0x4BF1540, r"\+ 0x230\]", r"\+ 0x9b0\]"), callers_are(0x4BF1540, [0x4C23010])])


@check("T5", "CharactersSeen entries age each tick and are dropped above 60")
def _():
    return all_of([flt(0x6489368, 60.0), refs(0x4C23010, 0x6489368)])


@check("T6", "shooting: TryFireWeapon has four callers; three take GetTrackedTarget")
def _():
    return all_of([callers_are(0x4D02610, [0x4CFB010, 0x4D122D0, 0x4D154D0, 0x4D3B250]),
                   has(0x4CFB010, r"call 0x4b50fb0"), has(0x4D122D0, r"call 0x4b50fb0"),
                   has(0x4D154D0, r"call 0x4b50fb0")])


@check("T7", "controller virtual 'saw a character' (slot 298), and who adds known enemies")
def _():
    got = callers(0x4BF2A70)
    want = {0x4B62070, 0x4B22FF0, 0x4B22CB0, 0x4C23010, 0x4B7C380, 0x4DCB030, 0x4E181D0}
    return all_of([slots(298, controllers(0x4B62070, 0x4B22FF0, 0x4B22CB0, 0x4B22530)),
                   (want <= got, f"AddKnownEnemy callers lack {sorted(f'{x:X}' for x in want - got)}")])


@check("T8", "hearing virtuals: slot 312 (on heard) then slot 299 (heard a character)")
def _():
    return all_of([slots(312, {"ACyberneticController": 0x4B5C4C0, "ASuspectController": 0x4B1FB70}),
                   slots(299, controllers(0x4B5CA20, 0x4B20370, 0x4B201F0, 0x4B201E0)),
                   has(0x4B5C4C0, r"\+ 0x958\]")])


@check("T9", "the controller tick releases queued sight, sound and damage senses through slots 311, 312, 313")
def _():
    return has(0x4B7D1E0, r"\+ 0x850\]", r"\+ 0x860\]", r"\+ 0x870\]", r"call qword ptr \[rax \+ 0x9b8\]",
               r"call qword ptr \[rax \+ 0x9c0\]", r"0x9c8\]")


# ---- where the stock AI knows what it never perceived ----

@check("T10", "a suspect who hears an enemy gets the enemy's true position as LastKnownTargetPosition")
def _():
    return has(0x4B20370, r"mov rax, qword ptr \[rdi \+ 0x1a8\]", r"movups xmm0, xmmword ptr \[rax \+ 0x260\]",
               r"mov rax, qword ptr \[rsi \+ 0x428\]", r"movups xmmword ptr \[rax \+ 0x2b8\], xmm0")


@check("T11", "investigating: 1 s + 4 s after arriving, walk to the noise maker's true position (Instigator +0x298)")
def _():
    return all_of([has(0x4D15000, r"mov rax, qword ptr \[rsi \+ 0x298\]", r"\[rax \+ 0x260\]", r"call 0x4d1bc60",
                       r"addss xmm0, dword ptr \[rsi \+ 0x2c4\]"),
                   refs(0x4D15000, 0x6468AC4), refs(0x4D15000, 0x6489308),
                   flt(0x6468AC4, 1.0), flt(0x6489308, 4.0),
                   slots(89, {"UInvestigateStimulusActivity": 0x4D15000})])


@check("T12", "5 s after losing sight, head tracking picks among all known characters by true position")
def _():
    return all_of([callers_are(0x4BF1160, [0x4C23010]), has(0x4BF1160, r"\+ 0x260\]"),
                   refs(0x4C23010, 0x649FB54), flt(0x649FB54, 5.0)])


@check("T13", "controller slot 279 returns an actor's true position, and is shared by all four controllers")
def _():
    return all_of([slots(279, controllers(0x4B4F650, 0x4B4F650, 0x4B4F650, 0x4B4F650)),
                   has(0x4B4F650, r"\+ 0x1a8\]", r"\+ 0x260\]")])


@check("T14", "combat moves ask slot 279 for the target, also for LastTrackedTarget")
def _():
    return all_of([has(0x4D12010, r"call 0x4b4fc80", r"\+ 0x8b8\]"),
                   has(0x4D12180, r"call 0x4b4fc80", r"\+ 0x8b8\]"),
                   has(0x4D11C00, r"\+ 0x8b8\]"), has(0x4D11930, r"\+ 0x8b8\]"),
                   has(0x4D0E400, r"call 0x4b50fb0", r"call 0x4b4fc80")])


@check("T15", "gaining a target adds me to the target's KnownEnemies with force")
def _():
    return has(0x4C23010, r"call 0x4bf2a70")


@check("T16", "SquadManager 'member saw a character' writes squadmates' LastKnownTargetPosition")
def _():
    return all_of([(0x4943D40 in callers(0x4DCF6A0), "4DCF6A0 not called by execOnMemberSeenCharacter"),
                   has(0x4DCF6A0, r"movups xmmword ptr \[\w+ \+ 0x2b8\]")])


# ---- movement ----

@check("T20", "combat moves read LastKnownTargetPosition")
def _():
    missing = []
    for rva in (0x4D0DF10, 0x4D0E400, 0x4D12010, 0x4D12180, 0x4D16030, 0x4D16A50, 0x4D186D0, 0x4D18C60):
        if not any(t.startswith("LastKnownTargetPosition") for _a, t in readers.scan(IMG, rva)[0]):
            missing.append(f"{rva:X}")
    return (not missing), f"no read in {missing}"


@check("T21", "fleeing picks its direction from NearestThreat(+0x5B0)")
def _():
    hit = any(t.startswith("NearestThreat") for _a, t in readers.scan(IMG, 0x4D0F170)[0])
    return hit, "4D0F170 does not read NearestThreat"


@check("T22", "RequestMoveAsync does nothing while the AI has a current activity (+0x888)")
def _():
    return has(0x4B72FE0, r"cmp qword ptr \[rcx \+ 0x888\], 0")


def main():
    global IMG
    IMG = pe.Image()
    wanted = sys.argv[1:]
    failed = ran = 0
    for ident, what, fn in CHECKS:
        if wanted and not any(ident.startswith(w) for w in wanted):
            continue
        ran += 1
        ok, detail = fn()
        failed += not ok
        print(f"{'ok  ' if ok else 'FAIL'}  {ident:4} {what}" + ("" if ok else f"\n        {detail}"))
    print(f"{ran - failed}/{ran} checks pass")
    sys.exit(1 if failed or not ran else 0)


if __name__ == "__main__":
    main()

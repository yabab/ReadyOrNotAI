"""Re-check what the landing of officers' breach grenades rests on (mod/src/breachthrow.cpp): that the
function it hooks is where a grenade leaves an AI's hand and nothing else, that no launcher's round can
come through it, and that the game's flight has room for the points NeoAI adds and flies them as they are.
Exits 1 if any of it does not hold. Only reads the exe; never launches it.

Usage: tools/pyvenv/Scripts/python.exe -I scripts/research/check_breach_throw.py
Needs research/bin/ron.exe (env RON_EXE overrides) and research/disasm/vtables.tsv.
Findings: docs/stock-ai/tactics.md, 4, and docs/stock-ai/hooks.md.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.append(HERE)
sys.dont_write_bytecode = True
import pe  # noqa: E402

SLOT = 228            # ABaseGrenade: a grenade leaves the hand of an AI
HOLDERS = {"ABaseGrenade", "ABaseGasGrenade"}
LAUNCHERS = ("AGrenadeLauncher", "AGrenadeProjectile", "ABulletProjectile")
PERFORM_BREACH = 0x4D90DB0
LAUNCHER_CLASS = 0x4838B60
GIVE_ITEM = 0x4D7CB50  # UThrowItemThroughDoorActivity, slot 150: hands the throw to the character
LAUNCH = 0x4A384C0
TICK, FLY = 0x4A55D50, 0x4A57F10  # every frame; the second ends the first while it is flying
ROOM = 30             # points of a flight's path the game makes room for
OWN = 12              # ...and uses at most, from the hand to the doorway

failed = 0


def say(ok, what, detail=""):
    global failed
    failed += not ok
    print(("ok    " if ok else "FAIL  ") + what + (": " + detail if detail else ""))


def disps(img, rva):
    """Every [register+offset] a function touches."""
    x86 = pe.capstone.x86
    return {op.mem.disp for ins in img.insns(rva) for op in ins.operands
            if op.type == x86.X86_OP_MEM and op.mem.base not in (x86.X86_REG_RIP, x86.X86_REG_RSP, x86.X86_REG_RBP)}


def main():
    source = open(os.path.join(pe.ROOT, "mod", "src", "breachthrow.cpp"), encoding="utf-8").read()
    release = int(re.search(r"kReleaseRva = (0x[0-9A-Fa-f]+);", source).group(1), 16)
    img = pe.Image()

    slots = {img.vtables[name][0] + SLOT * 8: name for name in HOLDERS}
    refs = img.data_refs(release)
    say(set(refs) == set(slots), f"{release:X} is slot {SLOT} of ABaseGrenade and ABaseGasGrenade, and in no other table",
        ", ".join(slots.get(r, f"{r:X}") for r in refs))
    callers = []
    for at in img.xref(release):
        start = img.entry(at)
        if start and any(ins.address < at < ins.address + ins.size and ins.mnemonic in ("call", "jmp", "lea")
                         for ins in img.insns(img.primary(at))):
            callers.append(f"{at:X}")
    say(not callers, "nothing calls it but through those tables", ", ".join(callers))
    for name in LAUNCHERS:
        if name not in img.vtables:
            say(False, f"{name} has a table to look in")
            continue
        say(release not in img.vslots(img.vtables[name][0]), f"{name} does not have it")

    breach = disps(img, PERFORM_BREACH)
    calls = {ins.operands[0].imm for ins in img.insns(PERFORM_BREACH)
             if ins.mnemonic == "call" and ins.operands[0].type == pe.capstone.x86.X86_OP_IMM}
    say(LAUNCHER_CLASS in calls and {0xB00, 0xB08} <= breach,
        "a breach asks whether the item is a launcher, and has an activity for each (+B08 launch, +B00 throw)")
    say({0x308, 0x2178, 0x2180} <= disps(img, GIVE_ITEM), "the throw goes to the character with the doorway's middle (+308)")

    # lea reg, [thrown + 5D0]; ...; cmp [reg + C], 1E: the array's room is made 30 when it is not.
    start = [(ins.mnemonic, ins.op_str) for ins in img.insns(LAUNCH, 60)]
    path = next((ops.split(",")[0] for name, ops in start if name == "lea" and "+ 0x5d0]" in ops), "?")
    say(("cmp", f"dword ptr [{path} + 0xc], {ROOM:#x}") in start, f"the game makes room for {ROOM} points of a flight")
    core = open(os.path.join(pe.ROOT, "core", "src", "throwing.cpp"), encoding="utf-8").read()
    most = int(re.search(r"kMostLegs = (\d+);", core).group(1))
    say(OWN + most + 1 <= ROOM, f"its own {OWN}, NeoAI's {most} and one more fit")
    touched = disps(img, TICK) | disps(img, FLY)
    ends = any(ins.mnemonic == "jmp" and ins.op_str == f"{FLY:#x}" for ins in img.insns(TICK))
    say(ends and {0x5D0, 0x5D8, 0x5EC} <= touched and not {0x5E0, 0x5E4, 0x5E8} & touched,
        "flying, it goes from point to point and does not ask which of them is a bounce")
    print("all of it holds" if not failed else f"{failed} do not hold")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

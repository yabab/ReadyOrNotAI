"""Re-check what the damage of a C2 charge rests on (mod/src/charge.cpp): that the blast is one call of the
function it hooks, once for a charge and with the numbers written down, that everybody takes its damage through
the one function wounds.cpp hooks, and that NeoAI's damage event is laid out as the game's. Exits 1 if any of
it does not hold. Only reads the exe; never launches it.

Usage: tools/pyvenv/Scripts/python.exe -I scripts/research/check_charge.py
Needs research/bin/ron.exe (env RON_EXE overrides) and research/disasm/vtables.tsv.
Findings: docs/stock-ai/attacks-and-noises.md, "The blast of a charge", and docs/stock-ai/hooks.md, 5g.
"""
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.append(HERE)
sys.dont_write_bytecode = True
import pe  # noqa: E402

DETONATE = 0x4A11C00   # APlacedC2Explosive::Multicast_OnC2Detonated_Implementation
EVENT_TABLE = 0x6CA6830  # FRadialDamageEvent
TAKE_DAMAGE_SLOT = 204
PEOPLE = ("AReadyOrNotCharacter", "ACyberneticCharacter", "ASWATCharacter", "APlayerCharacter")
DETONATED = 0x30C
MIRROR_POINTS = (0x508, 0x510)  # ADoor: front, back

failed = 0


def say(ok, what, detail=""):
    global failed
    failed += not ok
    print(("ok    " if ok else "FAIL  ") + what + (": " + detail if detail else ""))


def main():
    def constant(name, file):
        source = open(os.path.join(pe.ROOT, "mod", "src", file), encoding="utf-8").read()
        return int(re.search(rf"k{name}Rva = (0x[0-9A-Fa-f]+);", source).group(1), 16)

    radial, reaches = constant("Radial", "charge.cpp"), constant("Reaches", "charge.cpp")
    take = constant("TakeDamage", "wounds.cpp")
    img = pe.Image()
    x86 = pe.capstone.x86

    def target(ins):
        return ins.operands[0].imm if ins.mnemonic == "call" and ins.operands[0].type == x86.X86_OP_IMM else None

    # ---- The charge ----
    code = list(img.insns(DETONATE))
    calls = [i for i, ins in enumerate(code) if target(ins) == radial]
    say(len(calls) == 1, "a charge going off has one blast")
    at = calls[0] if calls else 0
    floats = set()
    for ins in code[max(at - 20, 0):at]:
        for op in ins.operands:
            if ins.mnemonic == "movss" and op.type == x86.X86_OP_MEM and op.mem.base == x86.X86_REG_RIP:
                floats.add(struct.unpack("<f", img.bytes(ins.address + ins.size + op.mem.disp, 4))[0])
    say({100.0, 300.0} <= floats, "full within 100 cm, none beyond 300")
    say(any(ins.mnemonic == "mov" and ins.op_str == "dword ptr [rsp + 0x58], 0xe" for ins in code[max(at - 20, 0):at]),
        "its lines go by channel 14, that of projectiles")
    read = {op.mem.disp for ins in code[max(at - 40, 0):at] for op in ins.operands if op.type == x86.X86_OP_MEM}
    say(set(MIRROR_POINTS) <= read, "it starts from the door's place for the mirror gun")
    first = next((i for i, ins in enumerate(code) if ins.mnemonic == "cmp" and f"+ {DETONATED:#x}]" in ins.op_str), None)
    last = next((i for i, ins in enumerate(code) if ins.mnemonic == "mov" and ins.op_str.startswith("byte ptr")
                 and f"+ {DETONATED:#x}], 1" in ins.op_str), None)
    say(first is not None and last is not None and first < at < last,
        "it asks first whether the charge has gone off already, and notes that it has after the blast")

    # ---- The blast ----
    blast = list(img.insns(radial))
    say(any(target(ins) == reaches for ins in blast), f"it asks {reaches:X} whether its line reaches somebody")
    say(any(ins.mnemonic == "test" and ins.op_str.endswith("+ 0x62], 4") for ins in blast),
        "it passes over whoever cannot be damaged (bCanBeDamaged)")
    say(any(ins.mnemonic == "call" and ins.op_str.endswith(f"+ {TAKE_DAMAGE_SLOT * 8:#x}]") for ins in blast),
        f"it deals its damage through virtual {TAKE_DAMAGE_SLOT}")
    for name in PEOPLE:
        say(name in img.vtables and img.vslots(img.vtables[name][0])[TAKE_DAMAGE_SLOT] == take,
            f"...which is {take:X} for {name}")

    # ---- The event ----
    table = [img.u64(EVENT_TABLE + 8 * i) - img.base for i in range(4)]
    head = [[(ins.mnemonic, ins.op_str) for ins in img.insns(f, 12)][:12] for f in table]
    say(head[1][0] == ("mov", "eax, 2"), "the event's virtual 1 gives its kind: 2")
    say(head[2][0] == ("test", "edx, 0xfffffffd"), "virtual 2 says yes to kinds 0 and 2")
    say(any("[rcx + 0x40]" in ops for _, ops in head[3]) and any("[r9]" in ops for _, ops in head[3]),
        "virtual 3 hands out the first of its hits (+40)")
    stores = {ins.op_str.split(",")[0].split("[")[1].rstrip("]") for ins in blast
              if ins.mnemonic in ("mov", "movss", "movups", "movsd") and ins.op_str.split(",")[0].endswith("]")
              and "[rbp" in ins.op_str.split(",")[0]}
    wanted = {"rbp - 0x30": "table", "rbp - 0x28": "type", "rbp - 0x20": "base", "rbp - 0x1c": "least",
              "rbp - 0x18": "inner", "rbp - 0x14": "outer", "rbp - 0x10": "falloff", "rbp - 8": "origin",
              "rbp + 0x10": "hits"}
    missing = [what for where, what in wanted.items() if where not in stores]
    say(not missing, "the event holds type, numbers, origin and hits at +8, +10 to +20, +28 and +40", ", ".join(missing))
    print("all of it holds" if not failed else f"{failed} do not hold")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

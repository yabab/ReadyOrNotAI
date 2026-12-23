"""Re-check the code facts marked C in docs/stock-ai/attacks-and-noises.md (static, read only).

Usage (tools/pyvenv python; env RON_EXE overrides the exe path):
    python -I check_claims_attacks.py        prints one line per claim, exits 1 if any fails
Run it first after a game patch: a FAIL names the claim that has to be read again.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pe  # noqa: E402
import name_users as nu  # noqa: E402

# constant rva, struct format, value, function that reads it, what it is
CONSTANTS = [
    (0x7188748, "<d", 150.0, 0x4B0D650, "AI melee sweep length, cm"),
    (0x6502348, "<f", -0.1, 0x4B29720, "AI melee facing dot needed at damage time"),
    (0x652F870, "<f", 25.0, 0x4B5F9F0, "player damage from a melee without a melee weapon"),
    (0x6521E40, "<f", 0.9, 0x4D13FB0, "less-lethal melee: facing dot for a sure hit"),
    (0x6489270, "<f", 2.5, 0x49A6570, "gunshot noise loudness"),
    (0x66FE870, "<f", 2000.0, 0x49A6570, "gunshot noise range"),
    (0x6892CF4, "<f", 1500.0, 0x49A6570, "suppressed gunshot noise range"),
]
# instruction rva, 32 bit immediate it stores, what it is
IMMEDIATES = [
    (0x4E777D9, 85.0, "character MeleeRange default (player melee length)"),
    (0x4E777E4, 5.0, "character MeleeDamage default"),
    (0x487086B, 50.0, "AMeleeWeapon MeleeDamage default"),
    (0x4E88855, 10.0, "player melee sweep radius"),
]
# class, vtable byte offset, function
SLOTS = [
    ("ACyberneticCharacter", 0xBF8, 0x4B09D80, "CanMelee"),
    ("ACyberneticCharacter", 0xC00, 0x4B29720, "Server_DoMelee_Implementation"),
    ("ACyberneticCharacter", 0xC10, 0x4B21290, "HandleMeleeHit"),
    ("ACyberneticCharacter", 0xC18, 0x4B0D650, "DoMeleeDamage"),
    ("ACyberneticCharacter", 0x1438, 0x4B21520, "OnMelee, AI victim"),
    ("ACyberneticCharacter", 0xB28, 0x4B1D1A0, "Multicast_OnKilled_Implementation"),
    ("ACyberneticCharacter", 0x1178, 0x4B265C0, "second DeathScream path"),
    ("APlayerCharacter", 0x1850, 0x4B5F9F0, "OnMelee, player victim"),
    ("UAnimNotify_ApplyMeleeDamage", 0x2C8, 0x4AF6010, "Notify"),
    ("ADoor", 0x660, 0x49E2430, "TakeDamage"),
    ("ADoor", 0x730, 0x49D07D0, "Multicast_ExplodeDoor_Implementation"),
    ("ABaseGrenade", 0x980, 0x498AEE0, "detonation"),
    ("ACyberneticController", 0x9C0, 0x4B5C4C0, "heard-noise handler"),
    ("ACyberneticController", 0x4F0, 0x4B7D1E0, "Tick, which runs the delayed hearing queue (call [rax+0x9c0] at 4B7E141)"),
]
# target, exact set of functions that call or jump to it
CALLERS = [
    (0x4B1C0B0, {0x4CFB010, 0x4D15E60}, "AI_DoMelee"),
    (0x4872540, {0x4B29720, 0x4EA4FB0}, "Execute_OnMelee"),
    (0x4759D10, {0x475C0B0, 0x47601C0, 0x47608C0, 0x47668D0}, "FAINoiseEvent::Compile"),
    (0x4B3C440, {0x4806D80, 0x49D2B90, 0x4A436E0, 0x4B201F0, 0x4B20370, 0x4B5C4C0}, "AddExposedToStimulusTag"),
    (0x2F1C480, None, "ApplyRadialDamageWithFalloff is used by the detonation"),
]
# FName, functions that call its thunk, "==" exact or ">=" at least
NAMES = [
    ("Server_DoMelee", {0x4AF6010}, "=="),
    ("Multicast_PlayInjuredScream", set(), "=="),
    ("Multicast_ExplodeDoor", {0x49E2430}, "=="),
    ("Multicast_PlayDoorKickEffects", {0x49CDE50}, "=="),
    ("Multicast_PlayDoorDamageSound", {0x49BE290, 0x49CDE50, 0x49DB5B0}, ">="),
    ("Multicast_PlayRawVO", {0x4EA9DD0}, ">="),
]
# field offset, functions in the game module that write it as a pointer
FIELD_WRITERS = [(0x2118, {0x4B04810, 0x4B0D650, 0x4D13FB0}, "PendingMeleeTarget")]
# tags ACyberneticController::BeginPlay (4B3EB20) names; the first run of them fills the aggressive list +0x948
AGGRESSIVE = ["Gunshot", "SuppressedGunshot", "RamDoor", "ExplosionClose", "ExplosionMedium", "ExplosionFar",
              "BulletHitSurface", "AlarmTrap", "GrenadeBounce", "GrenadeExplosion", "TrapAlert", "KickDoor",
              "ExplodeDoor", "SWATYellForCompliance", "DeathScream"]
GAME = range(0x4700000, 0x5000000)


def callers_of(img, target):
    return {w for kind, _at, w in nu.callers(img, target) if kind != "vslot"}


def name_callers(img, name):
    found = set()
    srvas = nu.string_rvas(img, name)
    if not srvas:
        return None
    for s in srvas:
        globs, _direct = nu.globals_and_users(img, s)
        for g in globs:
            for u in nu.users_of(img, g):
                found |= callers_of(img, u)
    return found


def fmt(rvas):
    return " ".join(f"{r:X}" for r in sorted(rvas or [])) or "-"


def main():
    img = pe.Image()
    results = []

    def check(ok, text):
        results.append(ok)
        print(("ok   " if ok else "FAIL ") + text)

    for rva, f, want, func, what in CONSTANTS:
        got = struct.unpack(f, img.bytes(rva, struct.calcsize(f)))[0]
        read = func in {img.primary(h) for h in img.xref(rva)}
        check(abs(got - want) < 1e-6 and read, f"{what}: [{rva:X}]={got:g}, read by {func:X}={read}")
    for rva, want, what in IMMEDIATES:
        ins = next(img.md.disasm(img.bytes(rva, 16), rva))
        imm = [op.imm for op in ins.operands if op.type == pe.capstone.x86.X86_OP_IMM]
        got = struct.unpack("<f", struct.pack("<I", imm[-1] & 0xFFFFFFFF))[0] if imm else None
        check(got == want, f"{what}: {rva:X} stores {got}")
    for cls, off, want, what in SLOTS:
        got = img.u64(img.vtables[cls][0] + off) - img.base
        check(got == want, f"{cls} +{off:#x} {what}: {got:X}")
    for target, want, what in CALLERS:
        got = callers_of(img, target)
        if want is None:
            ok = 0x498AEE0 in got
            check(ok, f"{what}: {target:X} called from 498AEE0={ok}")
        else:
            check(got == want, f"{what} {target:X} callers: {fmt(got)}")
    for name, want, mode in NAMES:
        got = name_callers(img, name)
        ok = got is not None and (got == want if mode == "==" else got >= want)
        check(ok, f"{name} native callers: {fmt(got)}")
    for disp, want, what in FIELD_WRITERS:
        got = {f for _a, f, text, w in img.field_access(disp) if w and f in GAME and text.startswith("mov qword")}
        check(got == want, f"{what} +{disp:#x} writers: {fmt(got)}")
    loaded = []
    for i in img.insns(0x4B3EB20):
        for op in i.operands:
            if i.mnemonic == "lea" and op.type == pe.capstone.x86.X86_OP_MEM and op.mem.base == pe.capstone.x86.X86_REG_RIP:
                t = i.address + i.size + op.mem.disp
                b = img.bytes(t, 40).split(b"\0")[0]
                if img.section_of(t) == ".rdata" and b.isalpha():
                    loaded.append(b.decode())
    first = loaded.index("Gunshot") if "Gunshot" in loaded else 0
    got = loaded[first:first + len(AGGRESSIVE)]
    check(got == AGGRESSIVE, f"aggressive noise tags: {', '.join(got)}")
    print(f"{results.count(True)}/{len(results)} ok")
    sys.exit(0 if all(results) else 1)


if __name__ == "__main__":
    main()

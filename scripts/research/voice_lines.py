"""Voice line keys each native caller hands to AReadyOrNotCharacter::PlayRawVO (4EA9DD0), static.

Usage (tools/pyvenv python; env RON_EXE overrides the exe path):
    python -I voice_lines.py                  caller function -> literals seen before its calls
    python -I voice_lines.py --check KEY=RVA  exit 1 unless function RVA passes a key containing KEY
PlayRawVO forwards to the Multicast_PlayRawVO RPC (ProcessEvent), see name_users.py.
Heuristic: the literals loaded into rdx in the 30 instructions before each call (static FString
globals are followed to their initialiser). A key built at run
time (row name, data asset) shows as nothing; read that caller with pe.py dis.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pe  # noqa: E402
import name_users as nu  # noqa: E402
from noise_tags import fname_of_global, literal, rip  # noqa: E402

PLAY_RAW_VO = 0x4EA9DD0


def collect(img):
    out = {}
    sites = [(at, who) for kind, at, who in nu.callers(img, PLAY_RAW_VO) if kind != "vslot"]
    cache, globs = {}, {}
    for at, who in sorted(sites):
        if who not in cache:
            cache[who] = list(img.insns(who))
        ins = cache[who]
        k = next((n for n, i in enumerate(ins) if i.address == at), None)
        if k is None:
            continue
        keys = out.setdefault(who, [])
        for i in ins[max(k - 30, 0):k]:
            if i.mnemonic != "lea" or i.reg_name(i.operands[0].reg) != "rdx" or rip(i) is None:
                continue
            t = rip(i)
            if img.section_of(t) == ".rdata":
                s = literal(img, t)
            else:  # a static FString, filled by its initialiser
                if t not in globs:
                    globs[t] = fname_of_global(img, t)
                s = globs[t]
            if s and len(s) > 3 and s.isprintable() and s not in keys:
                keys.append(s)
    return out


def main():
    img = pe.Image()
    found = collect(img)
    if "--check" in sys.argv:
        bad = 0
        for spec in sys.argv[sys.argv.index("--check") + 1:]:
            key, rva = spec.rsplit("=", 1)
            ok = any(key.lower() in k.lower() for k in found.get(int(rva, 16), []))
            print(("ok   " if ok else "FAIL ") + spec)
            bad += not ok
        sys.exit(1 if bad else 0)
    for who in sorted(found):
        if found[who]:
            print(f"{who:X} {img.name(who)[:50]:50} {', '.join(found[who])}")
    print(f"callers: {len(found)}")


if __name__ == "__main__":
    main()

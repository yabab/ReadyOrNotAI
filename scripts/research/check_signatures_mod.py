"""Check every hook address the mod has against the shipping exe, without launching it.

Usage (tools/pyvenv python):  check_signatures_mod.py
Reads the k<Name>Rva / k<Name>Bytes pairs out of mod/src/natives.cpp, parity.cpp, lights.cpp,
hunt.cpp, mission.cpp, vip.cpp, resolve.cpp, handover.cpp, breachthrow.cpp and charge.cpp,
and the places in the officers' class table that parity.cpp goes by. Exits 1 if one does not match
or if none are found.
"""
import os
import re
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import pe


def read(name):
    return open(os.path.join(pe.ROOT, "mod", "src", name), encoding="utf-8").read()


def main():
    parity = read("parity.cpp")
    source = read("natives.cpp") + parity + "".join(map(read, ("lights.cpp", "hunt.cpp", "mission.cpp", "vip.cpp",
                                                                     "resolve.cpp", "handover.cpp", "breachthrow.cpp",
                                                                     "charge.cpp")))
    rvas = dict(re.findall(r"uintptr_t k(\w+)Rva = (0x[0-9A-Fa-f]+);", source))
    texts = re.findall(r'char\* k(\w+)Bytes =\s*((?:"[^"]*"\s*)+);', source)
    img = pe.Image()
    bad = 0
    checked = 0
    for name, literal in texts:
        if name not in rvas:
            continue
        pattern = "".join(re.findall(r'"([^"]*)"', literal)).split()
        have = img.bytes(int(rvas[name], 16), len(pattern))
        ok = len(have) == len(pattern) and all(p == "??" or int(p, 16) == b for p, b in zip(pattern, have))
        checked += 1
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {rvas[name]:>10} k{name}")
    table = int(re.search(r"kOfficerTable = (0x[0-9A-Fa-f]+);", parity).group(1), 16)
    for slot, expected in ((0xF00 // 8, rvas["Empty"]), (0xF30 // 8, rvas["OfficerHurts"])):
        ok = img.vslots(table)[slot] == int(expected, 16) and table == img.vtables["ASWATCharacter"][0]
        checked += 1
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {expected:>10} in slot {slot} of ASWATCharacter")
    print(f"{checked} hook addresses checked, {bad} do not match")
    return 1 if bad or not checked else 0


if __name__ == "__main__":
    sys.exit(main())

"""Check every hook address the mod has against the shipping exe, without launching it.

Usage (tools/pyvenv python):  check_signatures_mod.py
Reads the k<Name>Rva / k<Name>Bytes pairs out of mod/src/natives.cpp. Exits 1 if one does not
match or if none are found.
"""
import os
import re
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import pe


def main():
    source = open(os.path.join(pe.ROOT, "mod", "src", "natives.cpp"), encoding="utf-8").read()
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
    print(f"{checked} hook addresses checked, {bad} do not match")
    return 1 if bad or not checked else 0


if __name__ == "__main__":
    sys.exit(main())

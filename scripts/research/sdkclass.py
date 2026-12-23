"""Print class/struct definitions from the Dumper-7 CppSDK, without padding noise.

Usage: python -I sdkclass.py <SDK dir> Name [Name ...]   (names as in C++, e.g. ACyberneticController)
       python -I sdkclass.py <SDK dir> --list <regex>    (class/struct names matching regex)
"""
import glob
import os
import re
import sys


def blocks(sdk):
    for path in glob.glob(os.path.join(sdk, "*_classes.hpp")) + glob.glob(os.path.join(sdk, "*_structs.hpp")):
        with open(path, encoding="utf-8", errors="replace") as f:
            lines = f.read().split("\n")
        i = 0
        while i < len(lines):
            m = re.match(r"^(?:class|struct)\s+(?:(?:alignas|SDK_ALIGN)\([^)]*\)\s+)?([AUF]\w+|I\w+)(?:\s+final)?(?:\s*:\s*public\s+([\w:]+)[^{};]*)?\s*$", lines[i])
            if m and i + 1 < len(lines) and lines[i + 1].startswith("{"):
                j = i
                while j < len(lines) and not lines[j].startswith("};"):
                    j += 1
                yield m.group(1), m.group(2), path, lines[i:j + 1]
                i = j + 1
            else:
                i += 1


def clean(block):
    out = []
    for l in block:
        s = l.strip()
        if not s or s.startswith("#pragma") or "Pad_" in s or s in ("{", "public:", "private:", "protected:"):
            continue
        if s.startswith("static class") or "GetDefaultObj" in s or "UC_" in s or "BytePadding" in s:
            continue
        l = re.sub(r"\s*//\s*(0x[0-9A-F]+)\((0x[0-9A-F]+)\)\(([^)]*)\)", r"  // \1", l)
        l = re.sub(r"\s{2,}", " ", l.strip())
        out.append("  " + l)
    return out


def main():
    sdk = sys.argv[1]
    if sys.argv[2] == "--list":
        rx = re.compile(sys.argv[3], re.I)
        for name, base, path, _ in blocks(sdk):
            if rx.search(name):
                print(f"{name} : {base}  [{os.path.basename(path)}]")
        return
    want = set(sys.argv[2:])
    for name, base, path, block in blocks(sdk):
        if name in want:
            print(f"\n=== {name} : {base} [{os.path.basename(path)}]")
            print("\n".join(clean(block)))


if __name__ == "__main__":
    main()

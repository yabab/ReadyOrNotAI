"""Check every byte signature in a table: it must match exactly once, at the listed RVA.

Usage (tools/pyvenv python; env RON_EXE overrides the exe path):
    python -I check_signatures_attacks.py [table]
table defaults to docs/stock-ai/attacks-and-noises.md. A markdown row "| `RVA` | label | `AA BB ??` |"
or a tab separated line "RVA<TAB>label<TAB>AA BB ??" counts; everything else is ignored.
Exits 1 on a signature that does not match exactly once at its RVA, or if the table holds none.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import pe  # noqa: E402

DEFAULT = os.path.join(HERE, "..", "..", "docs", "stock-ai", "attacks-and-noises.md")
PATTERN = r"(?:[0-9A-F]{2}|\?\?)(?: (?:[0-9A-F]{2}|\?\?)){4,}"
ROW = re.compile(r"^(?:\| *`?)?([0-9A-F]{5,8})`?(?: *\| *|\t)([^|\t]+?)(?: *\| *|\t)`?(" + PATTERN + r")`? *\|? *$")


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT
    with open(path, encoding="utf-8") as f:
        rows = [m.groups() for m in map(ROW.match, f.read().splitlines()) if m]
    img = pe.Image()
    bad = 0
    for rva, label, pattern in rows:
        hits = img.scan(pattern, 3)
        ok = hits == [int(rva, 16)]
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {rva} {label}: {len(hits)} match(es) {' '.join(f'{h:X}' for h in hits)}")
    print(f"{len(rows) - bad}/{len(rows)} ok")
    sys.exit(1 if bad or not rows else 0)


if __name__ == "__main__":
    main()

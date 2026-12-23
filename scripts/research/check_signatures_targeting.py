"""Check that each byte signature matches exactly one place in the exe, at the RVA claimed.
Exits 1 on any failure. Read only.

Usage: tools/pyvenv/Scripts/python.exe -I scripts/research/check_signatures_targeting.py [list.tsv]
  list.tsv  <rva><TAB><name><TAB><pattern> per line, default targeting_signatures.tsv beside this file
  env RON_EXE overrides the exe (default research/bin/ron.exe)
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.append(HERE)
sys.dont_write_bytecode = True
import pe  # noqa: E402


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "targeting_signatures.tsv")
    img = pe.Image()
    failed = checked = 0
    with open(path, encoding="utf-8") as f:
        for line in f:
            if not line.strip() or line.startswith("#"):
                continue
            rva_text, name, pattern = line.rstrip("\n").split("\t")
            rva = int(rva_text, 16)
            hits = img.scan(pattern, 4)
            checked += 1
            if hits == [rva]:
                print(f"ok    {rva:X}  {name}")
            else:
                failed += 1
                print(f"FAIL  {rva:X}  {name}: matches at {[f'{h:X}' for h in hits] or 'nowhere'}")
    print(f"{checked - failed}/{checked} signatures match exactly once")
    sys.exit(1 if failed or not checked else 0)


if __name__ == "__main__":
    main()

"""Find the native registration {name string, exec thunk} of a UFunction by name, and the calls
the thunk makes. Covers interface functions that execs.tsv has no line for.

Usage (tools/pyvenv python):  nativefunc.py Name [Name ...]
Exits 1 if a name has no registration (a Blueprint-only or event-only function).
"""
import os
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import pe


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    img = pe.Image()
    missing = 0
    for name in sys.argv[1:]:
        pattern = b"\0" + name.encode("ascii") + b"\0"
        found = False
        at = img.data.find(pattern)
        while at >= 0:
            string = img.rva_of_off(at + 1)
            for ref in img.data_refs(string) if string else []:
                thunk = img.u64(ref + 8) - img.base
                if img.section_of(thunk) != ".text":
                    continue
                found = True
                calls = []
                for _at, mnemonic, target, text in img.calls(thunk):
                    calls.append(f"{mnemonic} {target:X} {img.name(target)}".rstrip() if target is not None
                                 else f"{mnemonic} {text}")
                print(f"{name}: registration {ref:X} exec {thunk:X} -> " + "; ".join(calls))
            at = img.data.find(pattern, at + 1)
        if not found:
            print(f"{name}: no native registration")
            missing = 1
    return missing


if __name__ == "__main__":
    sys.exit(main())

"""For each key (UTF-16 and ASCII exact strings), list functions that reference it.
Usage: python -I strkeys.py Key [Key ...]"""
import os, sys
sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import pe
img = pe.Image()
for key in sys.argv[1:]:
    out = []
    for enc, z in (("utf-16-le", b"\0\0"), ("ascii", b"\0")):
        pat = key.encode(enc) + z
        i = img.data.find(pat)
        while i >= 0:
            step = 2 if len(z) == 2 else 1
            if img.data[i - step:i] == z:
                rva = img.rva_of_off(i)
                if rva:
                    for h in img.xref(rva):
                        f = img.primary(h)
                        out.append(f"{f:X}@{h:X} {img.name(f)}")
            i = img.data.find(pat, i + 1)
    print(f"{key}: " + (", ".join(out) if out else "(no code refs)"))

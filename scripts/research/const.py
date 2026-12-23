"""Print float/double constants at RVAs (Ghidra's _DAT_14xxxxxxx -> RVA xxxxxxx).
Usage: python -I const.py RVA [RVA ...]"""
import os, struct, sys
sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import pe
img = pe.Image()
for s in sys.argv[1:]:
    r = int(s, 16)
    if r >= img.base: r -= img.base
    b = img.bytes(r, 8)
    if len(b) < 8:
        print(f"{r:X}: (bss / not in file)")
        continue
    print(f"{r:X}: float={struct.unpack('<f', b[:4])[0]:g} double={struct.unpack('<d', b)[0]:g} int={struct.unpack('<I', b[:4])[0]:#x}")

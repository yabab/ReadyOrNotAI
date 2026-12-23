"""Find virtual calls/jumps through a given vtable byte offset.
Usage: python -I vcalls.py OFFSET [lo_rva hi_rva]
Matches `call/jmp qword ptr [reg+disp32]` and prints the containing function."""
import os, struct, sys
sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import pe

img = pe.Image()
off = int(sys.argv[1], 16)
lo = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x4700000
hi = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x5000000
blob = img.bytes(lo, hi - lo)
disp = struct.pack('<I', off)
i = 0
while True:
    i = blob.find(disp, i + 1)
    if i < 0:
        break
    if i < 2 or blob[i - 2] != 0xFF:
        continue
    modrm = blob[i - 1]
    if (modrm & 0xC0) != 0x80 or ((modrm >> 3) & 7) not in (2, 4) or (modrm & 7) == 4:
        continue
    rva = lo + i - 2
    ent = img.entry(rva)
    f = img.primary(ent[0]) if ent else None
    print(f"{rva:X}  in {f:X} {img.name(f) or str()}" if f else f"{rva:X}")

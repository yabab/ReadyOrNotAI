"""Parse a Dumper-7 IDAMappings (.idmap) file.

Format: third_party/Dumper-7/Dumper/Generator/Public/Generators/IDAMappingLayouts.h
Usage (as module):  m = load(path); m.execs, m.vtables, m.globals, m.structs
Usage (CLI):        python -I idmap.py <file.idmap> <out_dir>   -> execs.tsv, vtables.tsv, globals.tsv
"""
import os
import struct
import sys
from dataclasses import dataclass, field


@dataclass
class Idmap:
    execs: list = field(default_factory=list)      # (rva, "Class::Func", signature)
    vtables: list = field(default_factory=list)    # (rva, super_rva, name)
    globals: list = field(default_factory=list)    # (rva, type, name)
    structs: dict = field(default_factory=dict)    # name -> (super, size, [(name, type, off, size, isptr, bit)])


def load(path):
    data = open(path, "rb").read()
    hdr = struct.unpack_from("<BBBIIIIIIIIIIII", data, 0)
    magic, version = hdr[0], hdr[1]
    if magic != 0xD7:
        raise ValueError("bad idmap magic")
    (str_size, str_off, n_enum, enum_off, n_struct, struct_off, n_glob, glob_off,
     n_vt, vt_off, n_exec, exec_off) = hdr[3:]

    def s(off):
        if off == 0xFFFFFFFF:
            return ""
        p = str_off + off
        (n,) = struct.unpack_from("<H", data, p)
        return data[p + 2:p + 2 + n].decode("utf-8", "replace")

    out = Idmap()
    p = struct_off
    for _ in range(n_struct):
        name, sup, size, _align, n = struct.unpack_from("<IIiii", data, p)
        p += 20
        members = []
        for _ in range(n):
            mtype, mname, off, msize, _dim, isptr, bit = struct.unpack_from("<IIiii?B", data, p)
            p += 22
            members.append((s(mname), s(mtype), off, msize, isptr, bit))
        out.structs[s(name)] = (s(sup), size, members)

    p = glob_off
    for _ in range(n_glob):
        rva, t, n = struct.unpack_from("<III", data, p)
        p += 12
        out.globals.append((rva, s(t), s(n)))

    p = vt_off
    for _ in range(n_vt):
        rva, sup, n = struct.unpack_from("<III", data, p)
        p += 12
        out.vtables.append((rva, sup, s(n)))

    p = exec_off
    rec = 20 if version >= 2 else 16
    for _ in range(n_exec):
        _mangled, unmangled, rva = struct.unpack_from("<III", data, p)
        sig = s(struct.unpack_from("<I", data, p + 12)[0]) if version >= 2 else ""
        p += rec
        out.execs.append((rva, s(unmangled), sig))
    return out


def main():
    m = load(sys.argv[1])
    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, "execs.tsv"), "w", encoding="utf-8") as f:
        for rva, name, sig in sorted(m.execs, key=lambda e: e[1]):
            f.write(f"{rva:08X}\t{name}\t{sig}\n")
    with open(os.path.join(out, "vtables.tsv"), "w", encoding="utf-8") as f:
        for rva, sup, name in sorted(m.vtables, key=lambda e: e[2]):
            f.write(f"{rva:08X}\t{sup:08X}\t{name}\n")
    with open(os.path.join(out, "globals.tsv"), "w", encoding="utf-8") as f:
        for rva, t, name in m.globals:
            f.write(f"{rva:08X}\t{name}\t{t}\n")
    print(f"structs={len(m.structs)} execs={len(m.execs)} vtables={len(m.vtables)} globals={len(m.globals)}")


if __name__ == "__main__":
    main()

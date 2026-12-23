"""Static analysis helper for the shipping exe (no launch, read only).

Usage: python -I pe.py <command> [args]     (run with tools/pyvenv; env RON_EXE overrides the exe path)
  dis <rva|Class::Func> [maxInsns]   disassemble one function, annotating call targets and strings
  thunk <Class::Func>                show a UFunction exec thunk and the native calls it makes
  calls <rva>                        call/jmp targets of a function
  xref <rva>                         code locations that reference an address (rel32 / rip-relative)
  str <text> [--w]                   find ASCII (or --w UTF-16) string and the functions referencing it
  sig <rva>                          unique byte signature for a function start
  find "<AA BB ?? CC>"               scan .text for a signature
  vt <ClassName> [from] [to]         dump vtable slots, marking overrides versus the super class
  off <rva>                          which class vtable(s) contain this function
"""
import os
import re
import struct
import sys
from functools import cached_property

import capstone
import numpy as np
import pefile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
EXE = os.environ.get("RON_EXE", os.path.join(ROOT, "research", "bin", "ron.exe"))
DIS = os.path.join(ROOT, "research", "disasm")


def read_tsv(path):
    if not os.path.exists(path):
        return []
    with open(path, encoding="utf-8") as f:
        return [l.rstrip("\n").split("\t") for l in f if l.strip() and not l.startswith("#")]


class Image:
    def __init__(self, path=EXE):
        self.pe = pefile.PE(path, fast_load=True)
        self.base = self.pe.OPTIONAL_HEADER.ImageBase
        self.data = open(path, "rb").read()
        self.sections = [(s.Name.rstrip(b"\0").decode(), s.VirtualAddress, s.Misc_VirtualSize,
                          s.PointerToRawData, s.SizeOfRawData) for s in self.pe.sections]
        self.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        self.md.detail = True

    def sec(self, name):
        return next(s for s in self.sections if s[0] == name)

    def off(self, rva):
        for _n, va, vs, raw, rs in self.sections:
            if va <= rva < va + max(vs, rs):
                if rva - va >= rs:
                    return None
                return raw + (rva - va)
        return None

    def rva_of_off(self, off):
        for _n, va, _vs, raw, rs in self.sections:
            if raw <= off < raw + rs:
                return va + (off - raw)
        return None

    def bytes(self, rva, n):
        o = self.off(rva)
        return b"" if o is None else self.data[o:o + n]

    def u64(self, rva):
        b = self.bytes(rva, 8)
        return struct.unpack("<Q", b)[0] if len(b) == 8 else 0

    def section_of(self, rva):
        for n, va, vs, _raw, _rs in self.sections:
            if va <= rva < va + vs:
                return n
        return None

    # ---- function table (.pdata) ----
    @cached_property
    def pdata(self):
        _n, va, vs, raw, rs = self.sec(".pdata")
        n = min(vs, rs) // 12
        a = np.frombuffer(self.data, dtype="<u4", count=n * 3, offset=raw).reshape(n, 3)
        return a[a[:, 0] != 0]

    def entry(self, rva):
        i = int(np.searchsorted(self.pdata[:, 0], rva, side="right")) - 1
        if i < 0:
            return None
        b, e, u = (int(x) for x in self.pdata[i])
        return (b, e, u) if b <= rva < e else None

    def primary(self, rva):
        """Follow chained unwind info to the real function start."""
        ent = self.entry(rva)
        while ent:
            b, e, u = ent
            hdr = self.bytes(u, 4)
            if not hdr or not (hdr[0] >> 3) & 4:
                return b
            count = hdr[2]
            chain = u + 4 + 2 * ((count + 1) & ~1)
            pb, pe_, pu = struct.unpack("<III", self.bytes(chain, 12))
            ent = (pb, pe_, pu)
        return rva

    def ranges(self, start):
        """All pdata ranges belonging to the function that starts at start."""
        ent = self.entry(start)
        if not ent:
            return None
        out = [(ent[0], ent[1])]
        i = int(np.searchsorted(self.pdata[:, 0], start, side="right"))
        while i < len(self.pdata):
            b, e, _u = (int(x) for x in self.pdata[i])
            if self.primary(b) != start:
                break
            out.append((b, e))
            i += 1
        return out

    def insns(self, start, limit=100000):
        rs = self.ranges(start)
        if rs is None:  # leaf function: walk until ret/jmp followed by padding
            rs = [(start, start + 0x400)]
            leaf = True
        else:
            leaf = False
        n = 0
        for b, e in rs:
            furthest = b
            for i in self.md.disasm(self.bytes(b, e - b), b):
                yield i
                n += 1
                if n >= limit:
                    return
                if leaf:
                    if i.mnemonic.startswith("j") and i.operands and i.operands[0].type == capstone.x86.X86_OP_IMM:
                        t = i.operands[0].imm
                        if b <= t < e:
                            furthest = max(furthest, t)
                    if i.mnemonic in ("ret", "jmp", "int3") and i.address + i.size > furthest:
                        return

    # ---- names ----
    @cached_property
    def names(self):
        d = {}
        for rva, name, *_ in read_tsv(os.path.join(DIS, "execs.tsv")):
            cls, fn = name.split("::", 1)
            d.setdefault(int(rva, 16), f"{cls}::exec{fn}")
        for rva, _s, name in read_tsv(os.path.join(DIS, "vtables.tsv")):
            d.setdefault(int(rva, 16), name)
        for row in read_tsv(os.path.join(DIS, "globals.tsv")):
            d[int(row[0], 16)] = row[1]
        for row in read_tsv(os.path.join(HERE, "names.tsv")):
            d[int(row[0], 16)] = row[1]
        return d

    def name(self, rva):
        return self.names.get(rva, "")

    def resolve(self, s):
        if re.fullmatch(r"(0x)?[0-9A-Fa-f]{4,8}", s):
            return int(s, 16)
        for rva, n in self.names.items():
            if n == s or n == s.replace("::", "::exec", 1):
                return rva
        raise SystemExit(f"unknown symbol {s}")

    def string_at(self, rva):
        if self.section_of(rva) != ".rdata":
            return None
        b = self.bytes(rva, 160)
        if len(b) > 6 and b[1] == 0 and b[3] == 0 and 32 <= b[0] < 127:
            end = 0
            while end + 1 < len(b) and (b[end] or b[end + 1]):
                if b[end + 1] or not (9 <= b[end] < 127):
                    return None
                end += 2
            return 'L"' + b[:end].decode("utf-16-le", "replace") + '"'
        z = b.find(b"\0")
        if z >= 4 and all(9 <= c < 127 for c in b[:z]):
            return '"' + b[:z].decode() + '"'
        return None

    def annotate(self, i):
        note = []
        for op in i.operands:
            if op.type == capstone.x86.X86_OP_MEM and op.mem.base == capstone.x86.X86_REG_RIP:
                t = i.address + i.size + op.mem.disp
                s = self.string_at(t)
                if s:
                    note.append(s)
                elif self.name(t):
                    note.append(self.name(t))
                else:
                    sec = self.section_of(t)
                    if sec == ".rdata" and i.mnemonic.endswith(("ss", "sd", "ps")):
                        raw = self.bytes(t, 8)
                        val = struct.unpack("<d" if i.mnemonic.endswith("sd") else "<f",
                                            raw if i.mnemonic.endswith("sd") else raw[:4])[0]
                        note.append(f"[{t:X}]={val:g}")
                    else:
                        note.append(f"-> {t:X}")
            elif op.type == capstone.x86.X86_OP_IMM and i.mnemonic in ("call", "jmp"):
                n = self.name(op.imm)
                if n:
                    note.append(n)
        return "  ; " + " ".join(note) if note else ""

    def calls(self, start):
        out = []
        for i in self.insns(start):
            if i.mnemonic in ("call", "jmp"):
                op = i.operands[0]
                if op.type == capstone.x86.X86_OP_IMM:
                    t = op.imm
                    if i.mnemonic == "jmp" and self.primary(t) == start:
                        continue
                    out.append((i.address, i.mnemonic, t, ""))
                else:
                    out.append((i.address, i.mnemonic, None, i.op_str))
        return out

    # ---- cross references ----
    @cached_property
    def _text(self):
        _n, va, vs, raw, rs = self.sec(".text")
        n = min(vs, rs)
        buf = np.frombuffer(self.data, dtype=np.uint8, count=n, offset=raw)
        return va, buf

    @cached_property
    def _rel32(self):
        _va, buf = self._text
        b = buf.astype(np.uint32)
        v = b[:-3] | (b[1:-2] << 8) | (b[2:-1] << 16) | (b[3:] << 24)
        return v.view(np.int32)

    @cached_property
    def _xindex(self):
        """(targets, sources) sorted by target, for every rel32 position that lands inside the image.
        Cached on disk; built for 0/1/4 byte trailing immediates."""
        cache = os.path.join(DIS, "xindex.npz")
        if os.path.exists(cache) and os.path.getmtime(cache) > os.path.getmtime(EXE):
            z = np.load(cache)
            return z["t"], z["s"]
        va, _ = self._text
        rel = self._rel32
        lo, hi = 0x1000, self.pe.OPTIONAL_HEADER.SizeOfImage
        base = np.arange(len(rel), dtype=np.int64) + va + 4 + rel
        ts, ss = [], []
        for tail in (0, 1, 4):
            t = base + tail
            idx = np.nonzero((t >= lo) & (t < hi))[0]
            ts.append(t[idx].astype(np.uint32))
            ss.append((idx + va).astype(np.uint32))
        t = np.concatenate(ts)
        s = np.concatenate(ss)
        order = np.argsort(t, kind="stable")
        t, s = t[order], s[order]
        np.savez(cache, t=t, s=s)
        return t, s

    def xref(self, target):
        """RVAs of rel32 fields in .text that resolve to target (tries 0/1/4 byte trailing imm).

        A raw scan: a hit can be coincidental, so confirm with dis."""
        t, s = self._xindex
        a = np.searchsorted(t, np.uint32(target), side="left")
        b = np.searchsorted(t, np.uint32(target), side="right")
        return sorted(set(int(x) for x in s[a:b]))

    def data_refs(self, target):
        """RVAs in data sections holding the absolute address of target (vtables, tables)."""
        pat = struct.pack("<Q", self.base + target)
        out = []
        for n, va, _vs, raw, rs in self.sections:
            if n in (".rdata", ".data"):
                i = self.data.find(pat, raw, raw + rs)
                while i >= 0:
                    if (i - raw) % 8 == 0:
                        out.append(va + i - raw)
                    i = self.data.find(pat, i + 1, raw + rs)
        return out

    def field_access(self, disp):
        """(rva, function, insn, is_write) for every instruction addressing [reg+disp] (disp >= 0x80).
        Matches by displacement only, so unrelated classes with a field at the same offset show up."""
        va, _ = self._text
        _n, tva, vs, raw, rs = self.sec(".text")
        blob = self.data[raw:raw + min(vs, rs)]
        pat = struct.pack("<I", disp)
        funcs = set()
        i = blob.find(pat)
        while i >= 0:
            ent = self.entry(va + i)
            if ent:
                funcs.add(self.primary(va + i))
            i = blob.find(pat, i + 1)
        out = []
        x86 = capstone.x86
        for f in sorted(funcs):
            for ins in self.insns(f):
                for k, op in enumerate(ins.operands):
                    if op.type == x86.X86_OP_MEM and op.mem.disp == disp and op.mem.base not in (
                            x86.X86_REG_RIP, x86.X86_REG_RSP, x86.X86_REG_RBP):
                        write = k == 0 and bool(op.access & capstone.CS_AC_WRITE)
                        out.append((ins.address, f, f"{ins.mnemonic} {ins.op_str}", write))
        return out

    # ---- signatures ----
    def scan(self, pattern, limit=10):
        toks = pattern.split()
        rx = b"".join(b"." if t.startswith("?") else re.escape(bytes([int(t, 16)])) for t in toks)
        _n, va, vs, raw, rs = self.sec(".text")
        hits = []
        for m in re.finditer(rx, self.data[raw:raw + min(vs, rs)], re.S):
            hits.append(va + m.start())
            if len(hits) >= limit:
                break
        return hits

    def signature(self, start, minlen=16, maxlen=128):
        """Unique pattern for a function start. Returns (pattern, kind): 'loose' wildcards struct
        offsets too (best across patches), 'strict' keeps them, None if neither is unique."""
        for kind in ("loose", "strict"):
            sig = self._signature(start, kind == "loose", minlen, maxlen)
            if sig:
                return sig, kind
        return None, None

    def _signature(self, start, mask_struct, minlen, maxlen):
        toks = []
        for i in self.insns(start):
            b = list(i.bytes)
            mask = [False] * len(b)
            enc = i.encoding
            for op in i.operands:
                if op.type == capstone.x86.X86_OP_MEM:
                    # rip-relative always moves; 32-bit struct offsets move when classes change
                    if enc.disp_size == 4 and (op.mem.base == capstone.x86.X86_REG_RIP or mask_struct):
                        for k in range(enc.disp_offset, enc.disp_offset + 4):
                            mask[k] = True
                elif op.type == capstone.x86.X86_OP_IMM:
                    if i.mnemonic in ("call", "jmp") or i.mnemonic.startswith("j"):
                        for k in range(enc.imm_offset, enc.imm_offset + enc.imm_size):
                            mask[k] = True
            toks += ["??" if m else f"{x:02X}" for x, m in zip(b, mask)]
            if len(toks) >= minlen:
                sig = " ".join(toks)
                if len(self.scan(sig, 2)) == 1:
                    return sig
            if len(toks) >= maxlen:
                break
        return None

    # ---- vtables ----
    @cached_property
    def vtables(self):
        d = {}
        for rva, sup, name in read_tsv(os.path.join(DIS, "vtables.tsv")):
            d[name[:-4] if name.endswith("_VFT") else name] = (int(rva, 16), int(sup, 16))
        return d

    def vslots(self, rva, limit=1200):
        _n, tva, tvs, _r, _s = self.sec(".text")
        out = []
        starts = {v[0] for v in self.vtables.values()}
        for i in range(limit):
            if i and rva + i * 8 in starts:
                break
            p = self.u64(rva + i * 8)
            t = p - self.base
            if not (tva <= t < tva + tvs):
                break
            out.append(t)
        return out


def cmd_dis(img, rva, limit=100000):
    for i in img.insns(rva, limit):
        print(f"{i.address:8X}  {i.mnemonic:8} {i.op_str}{img.annotate(i)}")


def main():
    img = Image()
    cmd, a = sys.argv[1], sys.argv[2:]
    if cmd == "dis":
        cmd_dis(img, img.resolve(a[0]), int(a[1]) if len(a) > 1 else 100000)
    elif cmd == "thunk":
        for s in a:
            rva = img.resolve(s)
            print(f"== {s} exec={rva:X}")
            for at, mn, t, txt in img.calls(rva):
                print(f"   {at:8X} {mn} " + (f"{t:X} {img.name(t)}" if t is not None else txt))
    elif cmd == "calls":
        for at, mn, t, txt in img.calls(img.resolve(a[0])):
            print(f"{at:8X} {mn} " + (f"{t:X} {img.name(t)}" if t is not None else txt))
    elif cmd == "xref":
        t = img.resolve(a[0])
        for h in img.xref(t):
            f = img.primary(h)
            print(f"{h:8X} in function {f:X} {img.name(f)}")
        for d in img.data_refs(t):
            print(f"data {d:X}")
    elif cmd == "field":
        writes_only = "--w" in a
        for rva, f, text, w in img.field_access(int(a[0], 0)):
            if w or not writes_only:
                print(f"{rva:8X} {'W' if w else ' '} fn {f:X} {img.name(f):50} {text}")
    elif cmd == "str":
        wide = "--w" in a
        needle = a[0].encode("utf-16-le" if wide else "ascii")
        i = img.data.find(needle)
        count = 0
        while i >= 0 and count < 40:
            rva = img.rva_of_off(i)
            if rva is not None:
                s = i
                step = 2 if wide else 1
                while s >= step and img.data[s - step:s] != b"\0" * step:
                    s -= step
                srva = img.rva_of_off(s)
                refs = img.xref(srva)
                print(f"{srva:8X} {img.string_at(srva)}  refs: " +
                      ", ".join(f"{h:X}(fn {img.primary(h):X} {img.name(img.primary(h))})" for h in refs[:8]))
                count += 1
            i = img.data.find(needle, i + 1)
    elif cmd == "sig":
        for s in a:
            rva = img.resolve(s)
            sig, kind = img.signature(rva)
            print(f"{rva:X} {s} [{kind}]: {sig}")
    elif cmd == "find":
        print(" ".join(f"{h:X}" for h in img.scan(a[0])))
    elif cmd == "vt":
        rva, sup = img.vtables[a[0]]
        slots = img.vslots(rva)
        base = img.vslots(sup) if sup and sup != 0xFFFFFFFF else []
        lo = int(a[1], 0) if len(a) > 1 else 0
        hi = int(a[2], 0) if len(a) > 2 else len(slots)
        print(f"{a[0]} vft={rva:X} super={sup:X} slots={len(slots)} superSlots={len(base)}")
        for i in range(lo, min(hi, len(slots))):
            mark = "new" if i >= len(base) else ("override" if base[i] != slots[i] else "")
            if mark or len(a) > 1:
                print(f"  [{i:3}] +{i * 8:#06x} {slots[i]:8X} {mark:8} {img.name(slots[i])}")
    elif cmd == "off":
        t = img.resolve(a[0])
        for d in img.data_refs(t):
            owners = [(n, v[0]) for n, v in img.vtables.items() if v[0] <= d]
            n, v = max(owners, key=lambda x: x[1]) if owners else ("?", 0)
            print(f"{n} slot {(d - v) // 8} (+{d - v:#x})")
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()

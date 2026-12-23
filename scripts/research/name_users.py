"""Who uses a UE FName literal, and who calls those users (static, read only).

Usage (tools/pyvenv python; env RON_EXE overrides the exe path):
    python -I name_users.py Name [Name ...]
    python -I name_users.py --expect 'Name=RVAhex[,RVAhex]' ...   exit 1 unless every RVA is among
                                                                  the users or callers of Name

For each Name (exact UTF-16 or ANSI literal, e.g. Multicast_PlayDoorSound or
&UKickDoorActivity::OnDoorKicked) prints
  global  the FName global(s) its static initialiser fills (none = the literal is used in place)
  user    functions that read that global: RPC/event thunks (they call ProcessEvent) and delegate binds
  caller  direct call/jmp sites of each user, and vtable slots holding it
A native caller of an RPC thunk therefore goes through ProcessEvent with that Name.
An ANSI literal also sits in the exec registration tables, so some "user" lines are registrations.
Exit 1 if a Name string is not in the exe or an --expect is not met.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pe  # noqa: E402


def string_rvas(img, name):
    """RVAs of the exact literal in .rdata, UTF-16 or ANSI."""
    out = []
    for needle, pad in ((name.encode("utf-16-le") + b"\0\0", b"\0"), (name.encode("ascii") + b"\0", b"\0")):
        i = img.data.find(needle)
        while i >= 0:
            rva = img.rva_of_off(i)
            if rva is not None and img.section_of(rva) == ".rdata" and img.data[i - len(pad):i] == pad:
                out.append(rva)
            i = img.data.find(needle, i + 1)
    return out


def rip_target(img, rva, prefix):
    """Target of a 7 byte rip-relative instruction at rva if it starts with prefix, else None."""
    b = img.bytes(rva, 7)
    if len(b) == 7 and b[:3] == prefix:
        return rva + 7 + struct.unpack("<i", b[3:])[0]
    return None


def globals_and_users(img, srva):
    """(FName globals initialised from the string, functions referencing the string directly)."""
    globs, direct = [], []
    for h in img.xref(srva):
        start = h - 3
        if rip_target(img, start, b"\x48\x8d\x15") != srva:  # lea rdx, [string]
            direct.append(img.primary(h))
            continue
        found = None
        for at in range(start - 16, start + 24):
            t = rip_target(img, at, b"\x48\x8d\x0d")  # lea rcx, [global]
            if t is not None and img.section_of(t) == ".data":
                found = t
                break
        if found:
            globs.append(found)
        else:
            direct.append(img.primary(h))
    return globs, direct


def func_of(img, hit):
    f = img.primary(hit)
    return f


def users_of(img, glob):
    out = []
    for h in img.xref(glob):
        f = func_of(img, h)
        ins = img.bytes(h - 3, 3)
        if ins == b"\x48\x8d\x0d":  # lea rcx: the initialiser itself
            continue
        out.append(f)
    return sorted(set(out))


def callers(img, target):
    out = []
    for h in img.xref(target):
        op = img.bytes(h - 1, 1)
        if op in (b"\xe8", b"\xe9") and img.primary(h - 1) != target:
            out.append(("call" if op == b"\xe8" else "jmp", h - 1, img.primary(h - 1)))
    for d in img.data_refs(target):
        owners = [(n, v[0]) for n, v in img.vtables.items() if v[0] <= d]
        if owners:
            n, v = max(owners, key=lambda x: x[1])
            if (d - v) // 8 < 1200:
                out.append(("vslot", d, f"{n} slot {(d - v) // 8} (+{d - v:#x})"))
    return out


def report(img, name):
    seen = set()
    srvas = string_rvas(img, name)
    if not srvas:
        print(f"== {name}: NOT FOUND")
        return None
    print(f"== {name}")
    for s in srvas:
        globs, direct = globals_and_users(img, s)
        users = set(direct)
        for g in globs:
            print(f"   global {g:X}")
            users.update(users_of(img, g))
        for u in sorted(users):
            seen.add(u)
            print(f"   user   {u:X} {img.name(u)}")
            for kind, at, who in callers(img, u):
                if kind == "vslot":
                    print(f"          vslot  {who}")
                else:
                    seen.add(who)
                    print(f"          caller {at:X} ({kind}) in {who:X} {img.name(who)}")
    return seen


def main():
    args = sys.argv[1:]
    expect = bool(args and args[0] == "--expect")
    if expect:
        args = args[1:]
    if not args:
        raise SystemExit(__doc__)
    img = pe.Image()
    bad = 0
    for a in args:
        name, _, want = a.rpartition("=") if expect else (a, "", "")
        seen = report(img, name)
        if seen is None:
            bad += 1
        elif expect:
            missing = [w for w in want.split(",") if int(w, 16) not in seen]
            if missing:
                print(f"   FAIL missing {missing}")
                bad += 1
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()

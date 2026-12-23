"""Print the vtable slots a class implements itself, judged against its sibling classes.

A slot is "own" when the function in it differs from the one most siblings have there.
Dumper-7 gives no super-class vtable for most game classes (pe.py `vt` needs one), so this
is how the anim notify, combat move and similar overrides are found.

Usage (tools/pyvenv python):
  vt_own.py <SiblingPrefix> <ClassName> [ClassName ...]
  e.g. vt_own.py UAnimNotify_ UAnimNotify_ApplyMeleeDamage UAnimNotify_AIThrowGrenade
Exits 1 if a class is unknown.
"""
import collections
import os
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import pe


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    img = pe.Image()
    prefix = sys.argv[1]
    siblings = {n: img.vslots(v[0]) for n, v in img.vtables.items() if n.startswith(prefix)}
    missing = 0
    for name in sys.argv[2:]:
        if name not in img.vtables:
            print(f"{name}: no vtable")
            missing = 1
            continue
        slots = img.vslots(img.vtables[name][0])
        print(f"{name} vft={img.vtables[name][0]:X} slots={len(slots)}")
        for i, fn in enumerate(slots):
            column = collections.Counter(s[i] for s in siblings.values() if i < len(s))
            common, count = column.most_common(1)[0]
            if fn != common:
                print(f"  [{i:3}] +{i * 8:#06x} {fn:8X} (siblings mostly {common:X}) {img.name(fn)}")
    return missing


if __name__ == "__main__":
    sys.exit(main())

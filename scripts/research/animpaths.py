"""List the variables an animation blueprint binds into its graph (property access paths).
Usage: python -I animpaths.py <asset.json> [regex]"""
import json, re, sys
pat = re.compile(sys.argv[2] if len(sys.argv) > 2 else ".", re.I)
found = set()
def walk(o):
    if isinstance(o, dict):
        p = o.get("Path")
        if isinstance(p, list) and p and all(isinstance(x, str) for x in p):
            found.add(".".join(p))
        for v in o.values():
            walk(v)
    elif isinstance(o, list):
        for v in o:
            walk(v)
walk(json.load(open(sys.argv[1], encoding="utf-8-sig")))
for f in sorted(found):
    if pat.search(f):
        print(f)

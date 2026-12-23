"""What the extracted assets say about non-gun attacks (read only).

Usage: python -I attack_assets.py [researchExtractedDir]     default: <repo>/research/extracted
Prints: every archetype / action preset with a Melee action, any throw or grenade action, the AI
data table rows carrying a knife or a grenade, and each grenade's damage radii. Needs json/ and json_weapons/ dumps (AssetDump).
Exits 1 if nothing is found in any of the three sections (wrong or stale dump folder).
"""
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..", "research", "extracted")


def load(path):
    with open(path, encoding="utf-8-sig") as f:
        return json.load(f)


def actions(node):
    """Names of melee entries: inline actions of ActionType Melee, and "... (PRESET)" entries."""
    if isinstance(node, dict):
        if node.get("ActionType") == "EAIAction::Melee":
            yield str(node.get("Name") or "?")
        if isinstance(node.get("Data"), dict) and "Melee" in str(node.get("Name")):
            yield str(node["Name"])
        for v in node.values():
            yield from actions(v)
    elif isinstance(node, list):
        for v in node:
            yield from actions(v)


def melee_users():
    out = {}
    base = os.path.join(ROOT, "json", "game", "ReadyOrNot", "Content", "Blueprints", "AI")
    for f in glob.glob(os.path.join(base, "**", "*.json"), recursive=True):
        names = sorted(set(actions(load(f))) - {"None", "?"})
        if names:
            out[os.path.relpath(f, base).replace("\\", "/")[:-5]] = names
    return out


def throw_actions():
    """Action entries of any archetype or preset whose name mentions a grenade or a throw."""
    out = {}
    base = os.path.join(ROOT, "json", "game", "ReadyOrNot", "Content", "Blueprints", "AI")

    def walk(node):
        if isinstance(node, dict):
            name = str(node.get("Name"))
            if isinstance(node.get("Data"), dict) and re.search("(?i)grenade|throw", name):
                yield name
            for v in node.values():
                yield from walk(v)
        elif isinstance(node, list):
            for v in node:
                yield from walk(v)

    for f in glob.glob(os.path.join(base, "**", "*.json"), recursive=True):
        names = sorted(set(walk(load(f))))
        if names:
            out[os.path.relpath(f, base).replace("\\", "/")[:-5]] = names
    return out


def carriers():
    rows = []
    for f in glob.glob(os.path.join(ROOT, "json_weapons", "**", "*AIDataTable*.json"), recursive=True):
        for obj in load(f):
            for row, value in obj.get("Rows", {}).items():
                found = sorted(set(re.findall(r"(Melee_Knife\w*?_C|Grenade_\w+?_C)\b", json.dumps(value))))
                if found:
                    rows.append((os.path.basename(f)[:-5], row, found))
    return rows


def grenades():
    out = {}
    for f in glob.glob(os.path.join(ROOT, "json_weapons", "**", "Grenade_*.json"), recursive=True):
        for obj in load(f):
            if obj.get("Name", "").startswith("Default__"):
                parts = []
                for d in obj.get("Properties", {}).get("DetonationDamage", []):
                    parts.append("%g..%g dmg, %g..%g cm%s" % (
                        d["MinDamageOnDetonation"], d["MaxDamageOnDetonation"], d["DamageInnerRadius"],
                        d["DamageOuterRadius"], ", second trace" if d["bUseSecondTrace"] else ""))
                out[os.path.basename(f)[:-5]] = parts
    return out


def main():
    m, c, g = melee_users(), carriers(), grenades()
    print("== Melee actions")
    for k in sorted(m):
        print(f"  {k}: {', '.join(m[k])}")
    print("== Throw or grenade actions")
    for k, names in sorted(throw_actions().items()):
        print(f"  {k}: {', '.join(names)}")
    print("== Knife / grenade carriers in AI data tables")
    for table, row, items in c:
        print(f"  {table} {row}: {', '.join(items)}")
    print("== Grenade detonation damage")
    for k in sorted(g):
        print(f"  {k}: {'; '.join(g[k]) or 'none'}")
    sys.exit(0 if m and c and g else 1)


if __name__ == "__main__":
    main()

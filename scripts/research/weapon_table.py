"""Resolve weapon blueprint defaults from AssetDump JSON and print handling data.

Usage: python -I weapon_table.py <jsonRoot> [--json out.json | --md]
jsonRoot is AssetDump's output directory (contains game/...). Inheritance is
followed through blueprint parents; values no blueprint sets fall back to the
native constructor defaults read from the exe (ABaseItem 0x4982230,
ABaseWeapon 0x49B1740).
"""
import collections
import glob
import json
import os
import re
import sys

NATIVE_DEFAULTS = {
    "ItemWeight": 0.0, "MovementSpeedMultiplier": 1.0, "bUseLowReady": True,
    "PushbackRangeOffset": 0.0, "LowReadyRangeOffset": 0.0,
    "QuickLeanMultiplier": 300.0, "FreeLeanMultiplier": 150.0,
    "InertiaDragAimRotation": 1.0, "InertiaDragAimLocation": 1.0,
    "InertiaDragStrafeRotation": 0.5, "InertiaDragStrafeLocation": 0.5,
    "FreeAimLimit": 4.0, "FreeAimLimitADS": 4.0, "FreeAimInterpSpeed": 0.0,
    "FreeAimInterpHipModifier": 0.0, "FreeAimInterpADSModifier": 0.0,
    "FreeAimSlowMoveModifier": 0.0, "FreeAimSlowMoveTolerance": 0.0,
    "FirstShotRecoil": 0.7, "FirstShotSpread": 0.1, "FirstShotResetTime": 0.2,
    "VelocitySpreadMultiplier": 0.01, "VelocityRecoilMultiplier": 0.005,
    "ADSSpreadMultiplier": 1.0, "ADSRecoilMultiplier": 1.0,
    "SpreadReturnRate": 10.0, "bIgnoreAmmoTypeSpread": False,
    "RecoilMultiplierPitch": 0.0, "RecoilMultiplierYaw": 0.0,
    "RecoilReturnPercentage": 0.9, "RecoilReturnInterpSpeed": 2.5,
    "RecoilInterpSpeed": 10.0, "RefireDelay": 0.0, "FireRate": 0.0,
    "BurstBulletCount": 3.0, "BulletDrag": 3000.0, "SpawnProjectileCount": 1,
    "SpreadPattern": {"Pitch": 0.0, "Yaw": 0.0, "Roll": 0.0},
}


def content_path(root, object_path):
    """Map an ObjectPath from the dump to the JSON file that holds it."""
    p = object_path.rsplit(".", 1)[0]
    if p.startswith("/Game/"):
        p = "game/ReadyOrNot/Content/" + p[len("/Game/"):]
    elif p.startswith("/ReadyOrNot"):
        parts = p.lstrip("/").split("/", 1)
        p = "game/ReadyOrNot/Plugins/GameFeatures/%s/Content/%s" % (parts[0], parts[1])
    return os.path.join(root, p + ".json")


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def resolve(root, path, seen=None):
    """Return (merged CDO properties, native parent, chain, missing)."""
    seen = seen or set()
    if path in seen or not os.path.exists(path):
        return {}, None, [], [path]
    seen.add(path)
    exports = load(path)
    cls = next((e for e in exports if e.get("Type") == "BlueprintGeneratedClass"), None)
    cdo = next((e for e in exports if e.get("Name", "").startswith("Default__")), None)
    if cls is None or cdo is None:
        return {}, None, [], []
    sup = cls.get("SuperStruct") or cls.get("Super") or {}
    name = sup.get("ObjectName", "")
    props, native, chain, missing = {}, None, [], []
    if name.startswith("Class'"):
        native = name[len("Class'"):-1]
    elif sup.get("ObjectPath"):
        props, native, chain, missing = resolve(root, content_path(root, sup["ObjectPath"]), seen)
    props = dict(props)
    props.update(cdo.get("Properties", {}))
    return props, native, chain + [cls["Name"]], missing


def weapons(root):
    out = {}
    for base, _dirs, files in os.walk(root):
        rel = base.replace("\\", "/")
        if not ("/Items/Weapons" in rel or "/Content/Weapons/" in rel):
            continue
        for f in files:
            if not f.endswith(".json"):
                continue
            props, native, chain, missing = resolve(root, os.path.join(base, f))
            if native is None or not any(k in native for k in ("Weapon", "Launcher", "Taser", "Pepper", "Shotgun", "Gun", "BeanBag")):
                continue
            merged = dict(NATIVE_DEFAULTS)
            merged.update(props)
            merged["_native"] = native
            merged["_chain"] = chain
            merged["_set"] = sorted(props)
            merged["_missing"] = missing
            merged["_dir"] = rel.split("/Content/", 1)[-1]
            out[f[:-5]] = merged
    return out


CLASSES = ["pistol", "smg", "rifle", "lmg", "shotgun", "sniper", "less", "tactical", "?"]
CLASS_OF = {"AssaultRifle": "rifle", "SMG": "smg", "LMG": "lmg", "Pistol": "pistol", "Shotgun": "shotgun",
            "Sniper": "sniper", "LessLethal": "less", "LongTactical": "tactical"}


def num(x):
    return ("%.3f" % x).rstrip("0").rstrip(".") or "0"


def ai_counts(root):
    """How often each weapon name appears in the AI loadout data tables."""
    cnt = collections.Counter()
    for f in glob.glob(os.path.join(root, "game", "**", "DataTables", "AI", "*.json"), recursive=True):
        with open(f, encoding="utf-8") as h:
            text = h.read()
        pat = r'"(?:ObjectName|AssetPathName)":\s*"[^"]*?((?:Primary|Secondary|BP_Primary|BP_Secondary|BP_Pis|Sniper)_[A-Za-z0-9_\-]+)'
        for m in re.findall(pat, text):
            cnt[m.replace("_C'", "")] += 1
    return cnt


def ammo_table(root):
    rows = load(os.path.join(root, "game/ReadyOrNot/Content/Blueprints/DataTables/AmmoDataTable.json"))[0]["Rows"]
    out = {}
    for name, row in rows.items():
        field = lambda p: next((v for k, v in row.items() if k.split("_")[0] == p), None)
        out[name] = (field("ProjectileCount"), field("SpreadPattern"))
    return out


def markdown(root, data):
    """Print the two tables used in docs/stock-ai/weapon-handling.md."""
    cnt, ammo, spread_rows, handling_rows = ai_counts(root), ammo_table(root), [], []
    for name, w in data.items():
        if w["_native"] not in ("BaseMagazineWeapon", "Shotgun", "PepperballGun"):
            continue
        if name.endswith(("_Temp", "_Chrome", "_FDE")):
            continue
        cls = CLASS_OF.get(str(w.get("ItemClass", "")).split("IC_")[-1], "?")
        fss, vsm = w["FirstShotSpread"], w["VelocitySpreadMultiplier"]
        pattern = max(abs(w["SpreadPattern"]["Yaw"]), abs(w["SpreadPattern"]["Pitch"]))
        types = w.get("AmmunitionTypes") or []
        pellets, asp = ammo.get(types[0] if types else None, (1, {"X": 0, "Y": 0}))
        ax, ay = abs(asp["X"]), abs(asp["Y"])
        fsrt = w.get("FirstShotResetTime", 0.2)
        recoil = w.get("RecoilPattern") or []
        first = w.get("FirstShotRecoil", 1) if fsrt > 0 else 1.0
        kick_p = max([abs(r["Pitch"]) for r in recoil], default=0) * first
        kick_y = 0 if cls == "rifle" else max([abs(r["Yaw"]) for r in recoil], default=0) * first
        modes = "/".join(m.split("_")[-1][0] for m in (w.get("AvailableFireModes") or []))
        cap = w.get("AmmoMax") or w.get("Capacity")
        key = (CLASSES.index(cls), -cnt.get(name, 0), name)
        spread_rows.append((key, [
            name, cls, str(cnt.get(name, 0)), modes, num(w["FireRate"]), num(cap) if cap else "",
            num(pattern), num(fss), num(vsm), "yes" if fsrt > 0 else "no", num(fss * pattern),
            num(fss * (pattern + vsm * 150)),
            "-" if not (ax or ay) else "%s/%s x%d" % (num(fss * ax), num(fss * ay), pellets),
            num(w["ADSSpreadMultiplier"]), "%s / %s" % (num(kick_p), num(kick_y)),
            num(w["RecoilMultiplierPitch"]), num((w.get("ProjectileMovementSpeed") or 0) / 100.0)]))
        mss = w.get("MovementSpeedScale") or {}
        handling_rows.append((key, [
            name, cls, num(w["ItemWeight"]) if w["ItemWeight"] else "unset",
            "/".join(num(w[k]) for k in ("InertiaDragAimRotation", "InertiaDragAimLocation",
                                         "InertiaDragStrafeRotation", "InertiaDragStrafeLocation")),
            "%s / %s" % (num(w["FreeAimLimit"]), num(w["FreeAimLimitADS"])), num(w["FreeAimInterpSpeed"]),
            "/".join(num(mss.get(a, 0)) for a in "XYZ"), num(w["LowReadyRangeOffset"])]))
    tables = (
        (["weapon", "class", "AI loadouts", "modes", "s/shot", "mag", "SP", "FSS", "VSM", "FSRT>0",
          "AI ± still", "AI ± at 150 cm/s", "AI pellets ± (yaw/pitch x n)", "ADS x", "kick P/Y",
          "kick growth", "m/s"], spread_rows),
        (["weapon", "class", "kg", "drag aimRot/aimLoc/strafeRot/strafeLoc", "free aim hip / ADS",
          "free aim interp", "move speed scale", "low-ready offset"], handling_rows))
    for header, rows in tables:
        print("| " + " | ".join(header) + " |")
        print("|" + "---|" * len(header))
        for _key, row in sorted(rows):
            print("| " + " | ".join(row) + " |")
        print()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    root = sys.argv[1]
    data = weapons(root)
    if "--md" in sys.argv:
        markdown(root, data)
        return
    if "--json" in sys.argv:
        with open(sys.argv[sys.argv.index("--json") + 1], "w", encoding="utf-8") as f:
            json.dump(data, f, indent=1, default=str)
    cols = ["ItemClass", "ItemWeight", "FireRate", "AvailableFireModes", "SpreadPattern", "FirstShotSpread",
            "VelocitySpreadMultiplier", "ADSSpreadMultiplier", "AmmunitionTypes", "bHitScan", "ProjectileMovementSpeed"]
    print("name\tnative\t" + "\t".join(cols))
    for name, w in sorted(data.items()):
        row = []
        for c in cols:
            v = w.get(c, "")
            if c == "SpreadPattern":
                v = "%g/%g" % (v.get("Yaw", 0), v.get("Pitch", 0))
            elif c == "AvailableFireModes":
                v = ",".join(x.split("_")[-1] for x in (v or []))
            elif c == "ItemClass":
                v = str(v).split("IC_")[-1]
            elif c == "AmmunitionTypes":
                v = ",".join(v or [])
            row.append(str(v))
        print(name + "\t" + w["_native"] + "\t" + "\t".join(row))
    bad = {n: w["_missing"] for n, w in data.items() if w["_missing"]}
    if bad:
        print("missing parents:", bad, file=sys.stderr)


if __name__ == "__main__":
    main()

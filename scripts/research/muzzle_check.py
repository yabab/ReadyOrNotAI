"""Compare each weapon's muzzle bone with its authored low-ready and pushback offsets.

GetLowReadyRange measures mesh origin -> "tag_muzzle" bone (+5 cm) and adds the offsets.

Usage: python -I muzzle_check.py <weaponJsonRoot> <meshbones.json>
weaponJsonRoot is AssetDump's output; meshbones.json is meshbones/MeshBones's output for
the extracted weapon meshes.
"""
import math
import os
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import weapon_table as wt


def item_mesh(root, path, seen=()):
    """The ItemMesh skeletal mesh of a weapon blueprint, following its parents."""
    if path in seen or not os.path.exists(path):
        return None
    exports = wt.load(path)
    for e in exports:
        if e.get("Type") == "SkeletalMeshComponent" and str(e.get("Name", "")).startswith("ItemMesh"):
            mesh = e.get("Properties", {}).get("SkeletalMesh") or e.get("Properties", {}).get("SkinnedAsset")
            if mesh:
                return mesh["ObjectPath"]
    cls = next((e for e in exports if e.get("Type") == "BlueprintGeneratedClass"), None)
    sup = (cls or {}).get("SuperStruct") or (cls or {}).get("Super") or {}
    if not sup.get("ObjectPath") or str(sup.get("ObjectName", "")).startswith("Class'"):
        return None
    return item_mesh(root, wt.content_path(root, sup["ObjectPath"]), seen + (path,))


def mesh_key(object_path):
    """Tail of the cooked file path, which is what the mesh dump is keyed by."""
    p = object_path.rsplit(".", 1)[0]
    if p.startswith("/Game/"):
        p = "Content/" + p[len("/Game/"):]
    elif p.startswith("/ReadyOrNot"):
        plugin, rest = p[1:].split("/", 1)
        p = "%s/Content/%s" % (plugin, rest)
    else:
        p = p.split("ReadyOrNot/", 1)[-1]
    return (p + ".uasset").lower()


def main():
    root, bones = sys.argv[1], wt.load(sys.argv[2])
    meshes = {k.lower(): v for k, v in bones.items()}
    print("weapon\tlow-ready offset\tpushback offset\tmuzzle bone cm\tmesh front cm\tmesh")
    for base, _dirs, files in os.walk(root):
        rel = base.replace("\\", "/")
        if not ("/Items/Weapons" in rel or "/Content/Weapons/" in rel):
            continue
        for f in sorted(files):
            path = os.path.join(base, f)
            props, native, _chain, _missing = wt.resolve(root, path)
            if native is None or not any(k in native for k in ("Weapon", "Shotgun", "Gun")):
                continue
            mesh = item_mesh(root, path)
            data = next((v for k, v in meshes.items() if mesh and k.endswith(mesh_key(mesh))), None)
            if data is None:
                continue
            muzzle = next((b["pos"] for b in data["bones"] if b["name"].lower() == "tag_muzzle"), None)
            print("%s\t%g\t%g\t%s\t%.1f\t%s" % (
                f[:-5], props.get("LowReadyRangeOffset", 0), props.get("PushbackRangeOffset", 0),
                "%.1f" % math.sqrt(sum(x * x for x in muzzle)) if muzzle else "NO BONE",
                data["origin"][1] + data["extent"][1], mesh.split("/")[-1].split(".")[0]))


if __name__ == "__main__":
    main()

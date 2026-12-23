"""Print when the anim notifies of the game's montages fire (melee hit, grenade release, breach).

Reads the installed game's paks (read only) with tools/repak, dumps the wanted files with the
AssetDump build in tools/cue4parse/out, and reads AnimationDataTable to turn row names (the
FNames the code passes to PlayMontageFromTableByName) into montages.

Usage: python -I montage_notifies.py <newEmptyDir> [Row ...]
  e.g. python -I montage_notifies.py D:\\tmp\\m tp_melee tp_spct_knife tp_spct_detonatevest
  Without rows, the ones backing docs/stock-ai/attacks-and-noises.md are used.
  RON_PAKS overrides the game's Paks folder.
Output per montage: length in seconds, rate scale, the animations it plays (slot, root
motion), then "time  notify" lines. A notify fires time/rate seconds after the start.
Exits 1 if a row or a montage is missing.
"""
import glob
import json
import os
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
PAKS = os.environ.get("RON_PAKS", r"C:\Program Files (x86)\Steam\steamapps\common\Ready Or Not\ReadyOrNot\Content\Paks")
REPAK = os.path.join(ROOT, "tools", "repak", "extracted", "repak.exe")
DUMP = os.path.join(ROOT, "tools", "cue4parse", "out", "AssetDump.exe")
TABLE = "ReadyOrNot/Content/Blueprints/Animation/AnimationDataTable"
ROWS = ["tp_melee", "tp_spct_knife", "tp_spct_knife_hesitate", "tp_spct_detonatevest", "tp_throw_grenade",
        "tp_swt_throwgrenade_r_throw", "tp_swt_throwgrenade_l_throw", "tp_swt_kickdoor_r", "tp_swt_kickdoor_l",
        "tp_swt_ramdoor", "tp_swt_shotgundoor_r", "tp_swt_c2_detonate"]


def pak_index():
    index = {}
    for pak in sorted(glob.glob(os.path.join(PAKS, "*.pak"))):
        out = subprocess.run([REPAK, "list", pak], capture_output=True, text=True).stdout
        for line in out.splitlines():
            index[line.strip().lower()] = (pak, line.strip())
    return index


def extract(index, stem, dest):
    for ext in (".uasset", ".uexp"):
        found = index.get((stem + ext).lower())
        if not found:
            return False
        pak, name = found
        path = os.path.join(dest, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as out:
            subprocess.run([REPAK, "get", pak, name], stdout=out, check=True)
    return True


def dump(paks_dir, json_dir):
    usmap = glob.glob(os.path.join(ROOT, "research", "sdk", "*", "Mappings", "*.usmap"))[0]
    subprocess.run([DUMP, paks_dir, usmap, json_dir], check=True, capture_output=True)


def load(json_dir, stem):
    # AssetDump keeps the name of the folder it read ("paks") at the top of its output.
    with open(os.path.join(json_dir, "paks", stem + ".json"), encoding="utf-8-sig") as f:
        return json.load(f)


def montages_of(row):
    seen = []

    def walk(node):
        if isinstance(node, dict):
            path = node.get("ObjectPath")
            if path and str(node.get("ObjectName", "")).startswith("AnimMontage"):
                stem = "ReadyOrNot/Content/" + path.split(".")[0][len("/Game/"):]
                if stem not in seen:
                    seen.append(stem)
            for value in node.values():
                walk(value)
        elif isinstance(node, list):
            for value in node:
                walk(value)

    walk(row)
    return seen


def sequences_of(montage):
    """(slot name, asset stem) of every animation a montage plays."""
    out = []
    for track in montage.get("Properties", {}).get("SlotAnimTracks", []):
        for segment in track.get("AnimTrack", {}).get("AnimSegments", []):
            path = (segment.get("AnimReference") or {}).get("ObjectPath")
            if path:
                out.append((track.get("SlotName"), "ReadyOrNot/Content/" + path.split(".")[0][len("/Game/"):]))
    return out


def montage_in(json_dir, stem):
    return next(e for e in load(json_dir, stem) if e.get("Type") == "AnimMontage")


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    work = os.path.abspath(sys.argv[1])
    paks_dir, json_dir = os.path.join(work, "paks"), os.path.join(work, "json")
    rows = sys.argv[2:] or ROWS
    index = pak_index()
    extract(index, TABLE, paks_dir)
    dump(paks_dir, json_dir)
    table = load(json_dir, TABLE)[0]["Rows"]
    missing = 0
    wanted = {}
    for row in rows:
        if row not in table:
            print(f"{row}: not in AnimationDataTable")
            missing = 1
            continue
        wanted[row] = montages_of(table[row])
        for stem in wanted[row]:
            if not extract(index, stem, paks_dir):
                print(f"{stem}: not in any pak")
                missing = 1
    dump(paks_dir, json_dir)
    for stem in sorted({s for stems in wanted.values() for s in stems}):
        for _slot, sequence in sequences_of(montage_in(json_dir, stem)):
            extract(index, sequence, paks_dir)
    dump(paks_dir, json_dir)
    for row, stems in wanted.items():
        print(f"== {row}")
        for stem in stems:
            montage = montage_in(json_dir, stem)
            props = montage.get("Properties", {})
            print(f"  {stem.split('/')[-1]}: length {props.get('SequenceLength', 0):.3f} s, rate "
                  f"{props.get('RateScale', 1.0):g}")
            for slot, sequence in sequences_of(montage):
                try:
                    root_motion = any(e.get("Properties", {}).get("bEnableRootMotion")
                                      for e in load(json_dir, sequence) if e.get("Type") == "AnimSequence")
                    print(f"    slot {slot}, {sequence.split('/')[-1]}, root motion {'yes' if root_motion else 'no'}")
                except FileNotFoundError:
                    print(f"    slot {slot}, {sequence.split('/')[-1]}, not dumped")
            for note in sorted(props.get("Notifies", []), key=lambda n: n.get("LinkValue", 0)):
                what = (note.get("Notify") or note.get("NotifyStateClass") or {}).get("ObjectName", "")
                name = what.split("'")[0] if what else note.get("NotifyName", "?")
                time = note.get("LinkValue", 0) + note.get("TriggerTimeOffset", 0)
                span = note.get("Duration", 0)
                print(f"    {time:6.3f}  {name}" + (f"  (for {span:.3f} s)" if span else ""))
    return missing


if __name__ == "__main__":
    sys.exit(main())

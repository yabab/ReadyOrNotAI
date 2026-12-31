"""Re-check what random fire by level rests on (core/src/aimless.cpp, mod/src/aimless.cpp): the levels'
names, which kind of suspect has the game's "Fire Randomly", whose table sends them out, what the order to
kill the civilians on Mirage at Sea is, and where a controller keeps the action it is at.
Exits 1 if any of it does not hold, 2 if the extracted files are not there. Only reads.

Usage: tools/pyvenv/Scripts/python.exe -I scripts/research/random_fire.py
Needs, under research/extracted (git-ignored; from the paks by repak and scripts/research/assetdump, text by
bp2txt.py): the archetypes, action presets and AI data tables as JSON, the level data (LD_*) as JSON, and
RoN_Boat_BarricadedSuspects as text. And research/bin/ron.exe (env RON_EXE overrides).
Findings: docs/stock-ai/tactics.md, 5, and docs/stock-ai/missions.md.
"""
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.append(HERE)
sys.dont_write_bytecode = True
import pe  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(HERE))
DATA = os.path.join(ROOT, "research", "extracted")
ACTION = "AIAction_FireRandomly"
SHOOTER = "Suspect_ActiveShooter"
ORDER = "Events.ActiveShooter"
ADDED = ("Club", "Hospital", "Lantern", "Boat")
# Tables named after something else than the level's files.
TABLE_OF = {"hotel": "sins"}
# Level data that is no mission of the campaign, or a part of one.
NO_MISSION = ("mainmenu", "station", "training", "home", "prison")

failed = 0


def say(ok, what, detail=""):
    global failed
    failed += not ok
    print(("ok    " if ok else "FAIL  ") + what + (": " + detail if detail else ""))


def files(pattern):
    """One file for each name: the same asset may have been extracted more than once."""
    found = {}
    for path in sorted(glob.glob(os.path.join(DATA, "json*", "**", pattern), recursive=True)):
        found.setdefault(os.path.basename(path).lower(), path)
    return found


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def levels_in_code():
    with open(os.path.join(ROOT, "core", "src", "aimless.cpp"), encoding="utf-8") as f:
        table = f.read().split("kLevels[] = {")[1].split("\n};")[0]
    rows = re.findall(r'\{"([^"]+)", "([^"]+)"((?:, (?:true|false))*)\}', table)
    return {code: (name, flags.split(", ")[1:]) for name, code, flags in rows}


def names(code_levels):
    data = {}
    for file, path in files("LD_*.json").items():
        code = file[3:-5]
        if code.startswith(NO_MISSION):
            continue
        text = json.dumps(load(path))
        name = re.search(r'"FriendlyLevelName": \{[^}]*"SourceString": "([^"]*)"', text)
        worlds = {w.lower() for w in re.findall(r"(?i)\bron_\w+_barricadedsuspects_core\b", text)}
        data[code] = (name.group(1) if name else "?", worlds)
    ours = {code.lower(): name for code, (name, _) in code_levels.items()}
    say(set(ours) == set(data), f"the {len(ours)} levels in the code are the game's",
        ", ".join(sorted(set(ours) ^ set(data))))
    wrong = [f"{c}: {ours[c]} / {data[c][0]}" for c in ours if c in data and ours[c].lower() != data[c][0].lower()]
    say(not wrong, "...by the names the menus have", "; ".join(wrong))
    wrong = [c for c in ours if c in data and f"ron_{c}_barricadedsuspects_core" not in data[c][1]]
    say(not wrong, "...and by those of their files", ", ".join(wrong))


def who_has_it():
    having = []
    for pattern in ("Suspect_*.json", "*_Suspect_*.json", "Civilian_*.json", "AP_*.json"):
        for file, path in files(pattern).items():
            if ACTION in json.dumps(load(path)):
                having.append(file[:-5])
    say(having == [SHOOTER.lower()], f"only {SHOOTER} has the action", ", ".join(having))
    main = [o for o in load(files(SHOOTER + ".json")[SHOOTER.lower() + ".json"]) if o["Type"] == "AIArchetypeData"][0]
    lists = [k for k, v in main["Properties"].items() if ACTION in json.dumps(v)]
    say(len(lists) == 1 and lists[0].lower().startswith("unalert"), "...while unaware and at no other time",
        ", ".join(lists))


def who_is_sent(code_levels):
    sent, added = set(), {}
    for file, path in files("*AIDataTable_*.json").items():
        code = re.sub(r"^(dt_)?aidatatable_", "", file[:-5])
        code = TABLE_OF.get(code, code)
        rows = next((o["Rows"] for o in load(path) if "Rows" in o), {})
        kinds = {r: ((v.get("Archetype") or {}).get("ObjectName", "'?'")).split("'")[1] for r, v in rows.items()}
        if SHOOTER in kinds.values():
            sent.add(code)
        if code in [a.lower() for a in ADDED]:
            added[code] = kinds
    flagged = {c.lower() for c, (_, flags) in code_levels.items() if flags[:1] == ["true"]}
    say(sent == flagged, "the levels whose table sends active shooters out", ", ".join(sorted(sent | flagged)))
    say(len(added) == len(ADDED), "the tables of the levels where it is added are there", ", ".join(sorted(added)))
    for code, kinds in sorted(added.items()):
        print(f"        {code}: " + ", ".join(f"{row} {kind}" for row, kind in kinds.items() if "Civilian" not in kind))


def the_order(code_levels):
    waits = [c for c, (_, flags) in code_levels.items() if flags[1:2] == ["true"]]
    say(waits == ["Boat"], "one level waits for the order", ", ".join(waits))
    found = glob.glob(os.path.join(DATA, "txt_maps", "**", "RoN_Boat_BarricadedSuspects.txt"), recursive=True)
    if not found:
        raise FileNotFoundError("RoN_Boat_BarricadedSuspects.txt")
    with open(found[0], encoding="utf-8") as f:
        text = f.read()
    fires = re.findall(r"FireEvent\(GameplayTag\{'([\w.]+)'\}", text)
    say(fires == [ORDER], "the yacht's script fires one event, the order", ", ".join(fires))
    targets = re.findall(r'"Targets": \["([\w.]+)"\]', text) + re.findall(r'EventsToFire = \["([\w.]+)"\]', text)
    say(ORDER not in targets, "...and nothing else there fires it", ", ".join(targets))
    asks = text.split("function Should Trigger Event")[1].split("\nobject ")[0]
    say(all(p in asks for p in ("GetCyberneticsCharacterByTag('IsOligarch')", "->IsActive()",
                                "CallFunc_BooleanOR_ReturnValue && CallFunc_IsActive_ReturnValue")),
        "...only while the Sheik (IsOligarch) is up and free")
    with open(files("AP_TargetNextCiv.json")["ap_targetnextciv.json"], encoding="utf-8") as f:
        say(ORDER in f.read(), "the game's execution of civilians waits for that same event")


def the_exe():
    img = pe.Image(os.environ["RON_EXE"]) if os.environ.get("RON_EXE") else pe.Image()

    def text(rva):
        return "\n".join(re.sub(r"\s+", " ", f"{i.mnemonic} {i.op_str}") for i in img.insns(rva))
    tick, swap = text(0x4B812C0), text(0x4B467F0)
    say(bool(re.search(r"lea r8, \[r\w+ \+ 0x920\](\n.*){1,3}\ncall 0x4b467f0", tick)),
        "a controller's next action takes the place of the one at +0x920")
    say(bool(re.search(r"mov qword ptr \[r\w+\], r\w+", swap)), "...which 4B467F0 writes where it is told to")


def main():
    code_levels = levels_in_code()
    names(code_levels)
    who_has_it()
    who_is_sent(code_levels)
    the_order(code_levels)
    the_exe()
    print("all holds" if not failed else f"{failed} do not hold")
    return 1 if failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (FileNotFoundError, KeyError, IndexError) as error:
        print(f"not extracted, or not as expected: {error!r}")
        sys.exit(2)

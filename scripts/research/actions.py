"""Summarise AIArchetypeData / AIActionPresetData assets: actions, weights, gates, considerations.

Usage: python -I actions.py <archetype-or-preset.json> [...]
"""
import json
import sys


def short(ref):
    if not ref:
        return "None"
    n = ref.get("ObjectName", "") if isinstance(ref, dict) else str(ref)
    return n.split("'", 1)[1].rstrip("'") if "'" in n else n


def inst(ref, objs):
    name = short(ref).split(":")[-1]
    cls = name.rsplit("_C_", 1)[0] if "_C_" in name else name.rsplit("_", 1)[0]
    o = objs.get(name, {})
    p = o.get("Properties") or {}
    params = []
    for k, v in p.items():
        if k == "Curve":
            keys = (v.get("EditorCurveData") or {}).get("Keys") or []
            params.append("curve=" + "/".join(f"({x['Time']:g},{x['Value']:g})" for x in keys) if keys else "curve")
        elif isinstance(v, dict) and "ObjectName" in v:
            params.append(f"{k}={short(v)}")
        else:
            params.append(f"{k}={json.dumps(v, separators=(',', ':'))}")
    return cls + (f"({', '.join(params)})" if params else "")


def action(d, objs, label=""):
    cls = short(d.get("CustomActionClass"))
    head = f"  * {d.get('Name')}  type={d.get('ActionType', '').split('::')[-1]}"
    if cls != "None":
        head += f" class={cls}"
    head += f" w={d.get('Weight'):g} thr={d.get('ScoreThreshold', 0):g}"
    for k in ("bDoOnce", "bAlwaysActive", "bCommitUntilEnd", "bCanInterruptAnyAction", "bDisallowWhenLastAlive",
              "bUseCooldown", "bCommitTimeFromConfig", "bCooldownFromConfig"):
        if d.get(k):
            head += f" {k[1:]}"
    for k in ("CommitTime", "Cooldown"):
        if d.get(k):
            head += f" {k}={d[k]:g}"
    for k in ("CommitTimeConfigKey", "CooldownConfigKey"):
        if d.get(k):
            head += f" {k}={d[k]}"
    ci = [x.get("Name") for x in d.get("CommitInterrupts") or []]
    if ci:
        head += f" interrupts={ci}"
    out = [head + label]
    for g in d.get("Gates") or []:
        extra = " NOT" if g.get("bNot") else ""
        cd = f" cooldown={g['Cooldown']:g}" if g.get("bUseCooldown") else ""
        out.append(f"      gate{extra} {inst(g.get('Type'), objs)}{cd}")
    for c in d.get("Considerations") or []:
        m = c.get("ScoringMethod", "").split("::")[-1][:3]
        out.append(f"      {m} x{c.get('Weight'):g} {inst(c.get('Type'), objs)}")
    return out


def main():
    for path in sys.argv[1:]:
        data = json.load(open(path, encoding="utf-8"))
        objs = {e["Name"]: e for e in data if "Name" in e}
        for e in data:
            p = e.get("Properties") or {}
            if e.get("Type") == "AIActionPresetData":
                print(f"== {e['Name']}")
                print("\n".join(action(p.get("Action", {}), objs)))
            elif e.get("Type") == "AIArchetypeData":
                print(f"== {e['Name']}")
                for k, v in p.items():
                    if k.endswith("Actions") and isinstance(v, list):
                        print(f" [{k}]")
                        for a in v:
                            if "Data" in a:
                                print("\n".join(action(a["Data"], objs)))
                            elif "Action" in a:
                                print("  (trait/squad) " + json.dumps(a)[:300])
                            else:
                                print("  " + json.dumps(a)[:300])
                    else:
                        print(f"  {k} = {json.dumps(v)[:200]}")


if __name__ == "__main__":
    main()

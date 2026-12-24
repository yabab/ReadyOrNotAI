"""Reads the melee-record lines of neoai.log ([Debug] ShotLog) and sums them up.

    python meleelog.py a.log [b.log ...] --measure        what the game's swing does
    python meleelog.py a.log [b.log ...] --assert         judge the test's swings (exit 1)

A record's label is what the test called the swing: cal-* (forced, predicted against
observed), good-* and bad-* (the gate decides), off-* (master switch off), and none for the
swings the AI started itself, which are filed under the latest `stage mark`.
"""

import argparse
import collections
import json
import math
import re
import statistics
import sys


def load(paths):
    """The records; where the watched AI was after each `stage mark` (a list of walks); and how
    often a swing was not chosen under each mark."""
    records, seen, refused = [], collections.defaultdict(list), collections.Counter()
    for path in paths:
        mark = ""
        with open(path, encoding="utf-8-sig", errors="replace") as log:
            for line in log:
                found = re.search(r"stage \d+ ok mark=(\S*)", line)
                if found:
                    mark = found.group(1)
                    seen[mark].append([])
                    continue
                found = re.search(r"stage \d+ ok crouch=.* pos=(-?\d+),(-?\d+),", line)
                if found and mark:
                    seen[mark][-1].append((float(found.group(1)), float(found.group(2))))
                    continue
                if re.search(r"Swing of \d+ not chosen", line):
                    refused[mark] += 1
                    continue
                at = line.find("melee-record ")
                if at < 0:
                    continue
                record = json.loads(line[at + len("melee-record "):].strip())
                tag = record.get("tag", "")
                record["label"] = tag.split(":", 1)[1] if ":" in tag else ""
                record["mark"] = mark
                records.append(record)
    return records, seen, refused


def spread(values, digits=0):
    if not values:
        return "-"
    mean = statistics.fmean(values)
    return f"{mean:.{digits}f} [{min(values):.{digits}f}..{max(values):.{digits}f}]"


def rms(values):
    return (sum(v * v for v in values) / len(values)) ** 0.5 if values else 0.0


def measure(records):
    groups = collections.OrderedDict()
    for r in records:
        groups.setdefault(r["label"] or "(game's own)", []).append(r)
    print(f"{'label':<18}{'n':>4}{'hit':>5}{'other':>6}{'lost':>5}  {'dt s':<22}{'advance cm':<22}"
          f"{'turn deg':<22}sweep met")
    for label, rows in groups.items():
        swept = [r for r in rows if "dt" in r]
        met = collections.Counter(r["sweep"].split(":")[0].split("/")[0] for r in swept)
        print(f"{label:<18}{len(rows):>4}{sum(r['hit'] for r in swept):>5}"
              f"{sum(r['struck'] == 'other' for r in swept):>6}{len(rows) - len(swept):>5}  "
              f"{spread([r['dt'] for r in swept], 3):<22}{spread([r['adv'] for r in swept]):<22}"
              f"{spread([r['turn'] for r in swept]):<22}{dict(met)}")

    print("\nBy montage (all swings):")
    by = collections.defaultdict(list)
    for r in records:
        if "dt" in r:
            by[(r.get("montage", "?"), r.get("rate", 0))].append(r)
    for (montage, rate), rows in sorted(by.items()):
        print(f"  {montage:<34} rate {rate:.2f}  n {len(rows):>3}  notify {spread([r['dt'] for r in rows], 3)} s")

    print("\nWhere the target was at the notify, model minus observed (cm), by animation:")
    by = collections.defaultdict(list)
    for r in records:
        # (The script moves the player about during the natural phase: no model sees that coming.)
        if "dt" in r and "mahead" in r and not r.get("blocked") and r["label"]:
            by[(r.get("w"), r.get("montage", "?"))].append(r)
    for (kind, montage), rows in sorted(by.items()):
        ahead = [r["mahead"] - r["ahead"] for r in rows]
        side = [r["mside"] - r["side"] for r in rows]
        print(f"  {kind:<7}{montage:<34} n {len(rows):>3}  ahead {spread(ahead, 1):<20}"
              f" rms {rms(ahead):5.1f}   side {spread(side, 1):<20} rms {rms(side):5.1f}")

    turning(records)

    print("\nReach: cm the body's middle was ahead at the notify, swings near dead ahead:")
    groups = collections.defaultdict(list)
    for r in records:
        if "ahead" in r and abs(r["side"]) < 12 and not r.get("blocked"):
            groups[(r.get("w"), r.get("tgrole"))].append(r)
    for (kind, who), rows in sorted(groups.items()):
        hits = [r["ahead"] for r in rows if r["struck"] == "target"]
        misses = [r["ahead"] for r in rows if r["struck"] == "none"]
        print(f"  {kind:<7}at {who:<9} farthest hit {max(hits, default=float('nan')):6.1f}"
              f"   nearest miss {min(misses, default=float('nan')):6.1f}   ({len(hits)} hits, {len(misses)} misses)")

    print("\nAdvance with nothing in the way (label *-free):")
    for who in sorted({r["label"].split("-")[0] for r in records if r["label"].endswith("-free")}):
        rows = [r for r in records if r["label"] == f"{who}-free" and "dt" in r]
        per = collections.defaultdict(list)
        for r in rows:
            per[r.get("montage", "?")].append(r)
        for montage, some in sorted(per.items()):
            print(f"  {who:<6} {montage:<34} n {len(some):>3}  ahead {spread([r['adv'] for r in some])}"
                  f"  side {spread([r['adr'] for r in some])}")


def eased(before, after, goal, seconds):
    """Rate (1/s) at which an angle closed on its goal between two ticks, None if it cannot
    be told: too near the goal already for the change to mean anything."""
    left = goal - before
    if seconds <= 0 or abs(left) < 5:
        return None
    share = (after - before) / left
    return -math.log(1 - share) / seconds if 0 <= share < 1 else None


def turning(records):
    """How fast the body comes round, and whether the eyes stay on the target, from the tick
    by tick record of each windup."""
    bodies = collections.defaultdict(list)
    errors = collections.defaultdict(lambda: ([], []))
    for r in records:
        trace = r.get("trace", [])
        for (t0, body0, eyes0, place0, middle0, speed0), (t1, body1, eyes1, place1, middle1, _) in zip(trace, trace[1:]):
            rate = eased(body0, body1, eyes1, t1 - t0)
            if rate is not None:
                of = (r["w"], "over 1 m/s" if speed0 > 100 else "slower")
                bodies[of + (round(r.get("rs", 0), 1),)].append(rate)
            errors[r["w"]][0].append(abs(eyes1 - place1))
            errors[r["w"]][1].append(abs(eyes1 - middle1))
    if not bodies and not errors:
        return
    print("\nTurning during the windup: rate at which the body closes on the eyes (1/s, median)")
    for (kind, pace, own), rates in sorted(bodies.items()):
        print(f"  {kind:<7}{pace:<11} the character's rate {own:<5} measured {statistics.median(rates):5.1f}  (n {len(rates)})")
    print("  and the eyes on the target:")
    for kind, (place, middle) in sorted(errors.items()):
        print(f"  {kind:<7}off the character's place {statistics.median(place):4.1f} deg, off the body's middle "
              f"{statistics.median(middle):4.1f} deg (median)")


class Verdict:
    def __init__(self):
        self.failed = 0

    def check(self, ok, what):
        print(f"  {'ok  ' if ok else 'FAIL'}  {what}")
        self.failed += not ok


def mean(values):
    return statistics.fmean(values) if values else float("nan")


def swept(records):
    return [r for r in records if "dt" in r]


def variant(record):
    """Which of the two animations the game played: 0 (_a_, _1_) or 1 (_b_, _2_)."""
    montage = record.get("montage", "")
    return int("_b_" in montage or "_2_" in montage)


def by_animation(done):
    """What the game's pick between two animations costs any forecast made before it.

    A forecast p of a hit is made before the pick, so even a perfect one (the mean of the
    two animations' odds pa and pb) is wrong by ((pa - pb) / 2)^2 on average over and above
    what is left once the animation is known. Returns that cost by the model's own odds, the
    same from what was observed (hit rates per scenario and animation), and the Brier score
    of the odds for the animation that was then played."""
    known = [r for r in done if "pa" in r]
    if not known:  # a log from before the odds per animation were written: allow nothing for it
        return 0.0, float("nan"), mean([(r["pred"] - r["hit"]) ** 2 for r in done])
    cost = mean([((r["pa"] - r["pb"]) / 2) ** 2 for r in known])
    hindsight = mean([((r["pb"] if variant(r) else r["pa"]) - r["hit"]) ** 2 for r in known])
    groups = collections.defaultdict(lambda: ([], []))
    for r in known:
        groups[r["label"]][variant(r)].append(r["hit"])
    seen = [((mean(a) - mean(b)) / 2) ** 2 for a, b in groups.values() for _ in a + b if a and b]
    return cost, mean(seen), hindsight


def calibration(records, verdict):
    """Predicted against observed, over swings taken whatever the odds."""
    rows = [r for r in records if r["label"].startswith("cal-")]
    done = swept(rows)
    print(f"\nPredicted against observed: {len(done)} swings ({len(rows) - len(done)} cut short by the game)")
    print(f"  {'':<22}{'n':>5}{'predicted':>11}{'observed':>10}")

    def line(name, some):
        if some:
            print(f"  {name:<22}{len(some):>5}{mean([r['pred'] for r in some]):>11.1%}"
                  f"{mean([r['hit'] for r in some]):>10.1%}")
        return some

    line("all", done)
    kinds = {kind: line(kind, [r for r in done if r["w"] == kind]) for kind in ("rifle", "pistol", "bare", "knife")}
    bands = [("predicted under 10%", 0.0, 0.1), ("predicted 10 to 90%", 0.1, 0.9), ("predicted over 90%", 0.9, 1.01)]
    by_band = [line(name, [r for r in done if low <= r["pred"] < high]) for name, low, high in bands]
    groups = collections.OrderedDict()
    for r in done:
        groups.setdefault(r["label"], []).append(r)
    print("\n  by scenario")
    for label, some in groups.items():
        line("  " + label, some)

    brier = mean([(r["pred"] - r["hit"]) ** 2 for r in done])
    cost, seen, hindsight = by_animation(done)
    print("\n  what the game's pick of animation costs (nobody can know it when deciding):")
    print(f"    by the odds for each animation {cost:.3f}, by the hit rates seen {seen:.3f}")
    split = collections.OrderedDict()
    for r in done:
        split.setdefault(r["label"], ([], []))[variant(r)].append(r)
    for label, (a, b) in split.items():
        if a and b and "pa" in a[0] and abs(mean([r["hit"] for r in a]) - mean([r["hit"] for r in b])) >= 0.5:
            print(f"    {label:<22} animation a {sum(r['hit'] for r in a)}/{len(a)} hit (odds "
                  f"{mean([r.get('pa', float('nan')) for r in a]):.0%}), b {sum(r['hit'] for r in b)}/{len(b)} "
                  f"(odds {mean([r.get('pb', float('nan')) for r in b]):.0%})")
    print()
    verdict.check(len(done) >= 300, f"at least 300 swings to compare ({len(done)})")
    verdict.check(len(done) >= 0.85 * len(rows), f"no more than 15% cut short ({len(rows) - len(done)}/{len(rows)})")
    gap = abs(mean([r["pred"] for r in done]) - mean([r["hit"] for r in done]))
    verdict.check(gap <= 0.05, f"all swings: predicted within 5 points of observed ({gap:.1%})")
    for kind, some in kinds.items():
        gap = abs(mean([r["pred"] for r in some]) - mean([r["hit"] for r in some])) if some else 1.0
        verdict.check(len(some) >= 40 and gap <= 0.08, f"{kind}: {len(some)} swings, {gap:.1%} apart (8 allowed)")
    low, middle, high = by_band
    verdict.check(len(low) >= 40 and mean([r["hit"] for r in low]) <= 0.08,
                  f"written off means missed: {mean([r['hit'] for r in low]):.1%} hit of {len(low)}")
    verdict.check(len(high) >= 80 and mean([r["hit"] for r in high]) >= 0.9,
                  f"near certain means hit: {mean([r['hit'] for r in high]):.1%} hit of {len(high)}")
    gap = abs(mean([r["pred"] for r in middle]) - mean([r["hit"] for r in middle])) if middle else 0.0
    verdict.check(len(middle) < 30 or gap <= 0.15, f"in between: {len(middle)} swings, {gap:.1%} apart (15 allowed)")
    # 0.08 is for what the model can know; the pick of animation comes on top.
    verdict.check(hindsight <= 0.08,
                  f"told the animation played, the odds tell hits from misses (Brier {hindsight:.3f}, 0.08 allowed)")
    verdict.check(brier <= 0.08 + cost,
                  f"and so do the odds as the AI has them (Brier {brier:.3f}, 0.08 + {cost:.3f} allowed)")


def gate(records, verdict):
    print("\nThe AI's own judgement")
    mine = [r for r in records if r["label"].startswith(("good-", "bad-"))]
    wrong = [r for r in mine if bool(r.get("gated")) != (r["perceived"] < r["min"])]
    verdict.check(bool(mine) and not wrong, f"held exactly when it believes less than it wants ({len(mine)} swings)")

    good = [r for r in mine if r["label"].startswith("good-")]
    taken = [r for r in good if not r.get("gated")]
    hits = swept(taken)
    verdict.check(len(good) >= 24 and len(taken) >= 0.85 * len(good),
                  f"a good swing is taken: {len(taken)} of {len(good)}")
    verdict.check(bool(hits) and mean([r["hit"] for r in hits]) >= 0.85,
                  f"and lands: {mean([r['hit'] for r in hits]):.1%} of {len(hits)}")
    bad = [r for r in mine if r["label"].startswith("bad-")]
    held = [r for r in bad if r.get("gated")]
    verdict.check(len(bad) >= 24 and len(held) >= 0.95 * len(bad),
                  f"a hopeless swing is held: {len(held)} of {len(bad)}")

    off = [r for r in records if r["label"].startswith("off-")]
    verdict.check(len(off) >= 8 and not any(r.get("gated") for r in off),
                  f"master switch off, nothing is held: {sum(bool(r.get('gated')) for r in off)} of {len(off)}")


def natural(records, seen, refused, verdict):
    """The AI left to itself beside the player."""
    print("\nLeft to themselves")
    phases = {}
    for name in ("on", "veto", "again", "off"):
        mark = f"natural-{name}"
        own = [r for r in records if r["mark"] == mark and not r["label"]]
        taken = [r for r in own if not r.get("gated")]
        done = swept(taken)
        hit = mean([r["hit"] for r in done]) if done else float("nan")
        walked = sum(math.dist(a, b) for walk in seen.get(mark, []) for a, b in zip(walk, walk[1:]))
        turned = refused[mark] + len(own) - len(taken)
        phases[name] = (taken, done, hit, walked, turned)
        print(f"  {mark:<14}{len(taken):>4} swings, {len(done)} reached the sweep, {hit:.0%} of those hit; "
              f"turned down {turned}; walked {walked / 100:.0f} m")

    taken, done, hit, walked, _ = phases["on"]
    verdict.check(len(taken) >= 3, f"with the gate on, the AI still swing ({len(taken)})")
    verdict.check(not any(r["perceived"] < r["min"] for r in taken), "never at odds it thinks too poor")
    verdict.check(len(done) >= 3 and hit >= 0.5, f"and mostly land ({hit:.0%} of {len(done)})")
    taken, _, _, walked, turned = phases["veto"]
    verdict.check(not taken and turned >= 1, f"told none can land, it swings no more ({len(taken)}; turned down {turned})")
    verdict.check(walked >= 400, f"and is not left stuck: it keeps coming ({walked / 100:.1f} m walked)")
    verdict.check(len(phases["again"][0]) >= 3, f"and swings again once it can ({len(phases['again'][0])})")
    verdict.check(len(phases["off"][0]) >= 3, f"switched off, the stock AI swings ({len(phases['off'][0])})")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("logs", nargs="+")
    parser.add_argument("--measure", action="store_true")
    parser.add_argument("--assert", dest="check", action="store_true")
    parser.add_argument("--plan", default="full")
    parser.add_argument("--json", help="also write the records, one JSON object a line")
    options = parser.parse_args()

    records, seen, refused = load(options.logs)
    if options.json:
        with open(options.json, "w", encoding="utf-8") as out:
            for record in records:
                out.write(json.dumps(record) + "\n")
    if not records:
        print("no melee records")
        return 1
    print(f"{len(records)} melee records")
    if options.measure:
        print()
        measure(records)
        return 0
    if options.plan == "smoke":
        done = swept(records)
        verdict = Verdict()
        verdict.check(len(done) >= 4, f"swings reach the sweep and are recorded ({len(done)})")
        return 1 if verdict.failed else 0
    verdict = Verdict()
    calibration(records, verdict)
    gate(records, verdict)
    natural(records, seen, refused, verdict)
    print(f"\n{'FAILED' if verdict.failed else 'passed'} ({verdict.failed} failed)")
    return 1 if verdict.failed else 0


if __name__ == "__main__":
    sys.exit(main())

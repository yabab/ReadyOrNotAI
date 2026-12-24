"""Predicted against observed hit rates from [Debug] ShotLog records in neoai.log.

    python shotlog.py LOG [LOG ...] [--assert] [--min-rounds N] [--json FILE]

With --assert the exit code is 1 when the records disagree with the model beyond the
limits given (see --help). Standard library only.

The model predicts hits along a clear line. The game also lets bullets through some cover,
which the model does not know: such a round (the game says hit, our trace along the line it
broadcast met the world first) is counted in "cover" and left out of the gap that is judged:
    gap = observed - cover - predicted
"""
import argparse
import json
import math
import re
import sys
from collections import defaultdict

RECORD = re.compile(r'shot-record (\{.*\})\s*$')
MODES = ('single', 'burst', 'auto')


def load(paths):
    records = []
    for run, path in enumerate(paths):
        with open(path, encoding='utf-8-sig', errors='replace') as log:
            for line in log:
                found = RECORD.search(line)
                if not found:
                    continue
                try:
                    r = json.loads(found.group(1))
                except ValueError:
                    continue
                r['run'] = run
                records.append(r)
    return records


def weapon(r):
    return re.sub(r'^(Primary|Secondary)_|_C$', '', r['w'])


def distance_band(r):
    d = r['dist'] / 100
    return '<6 m' if d < 6 else '6-11 m' if d < 11 else '11-18 m' if d < 18 else '18 m +'


def movement(r):
    me, them = r['speed'] > 50, r['across'] > 50
    return 'both move' if me and them else 'shooter moves' if me else 'target moves' if them else 'both still'


def visibility(r):
    v = r['visible']
    return 'whole' if v >= 0.85 else 'partly hidden' if v >= 0.45 else 'mostly hidden'


def odds_band(r):
    edges = (0.1, 0.25, 0.45, 0.65, 0.85)
    names = ('0-10%', '10-25%', '25-45%', '45-65%', '65-85%', '85-100%')
    return names[sum(r['pred'] >= e for e in edges)]


def stress_band(r):
    s = r['stress']
    return 'calm' if s < 0.2 else 'stressed' if s < 0.6 else 'very stressed'


DIMENSIONS = (
    ('weapon', weapon),
    ('distance', distance_band),
    ('movement', movement),
    ('visible', visibility),
    ('stance', lambda r: ('crouched' if r['crouch'] else 'standing') + ' at ' +
                         ('crouched' if r['tcrouch'] else 'standing')),
    ('mode', lambda r: MODES[r['mode']] + (' round 1' if r['round'] == 0 else
                                           ' rounds 2-3' if r['round'] < 3 else ' rounds 4+')),
    ('stress', stress_band),
    ('walking', lambda r: weapon(r) if r['speed'] > 50 else '(standing)'),
    ('predicted', odds_band),
)


def cluster(r):
    return (r['run'], r['sh'], r['string'])


def stats(rows, value):
    """n, mean prediction, observed share, gap and its standard error (rounds of one string
    share an error, so strings are the independent unit)."""
    n = len(rows)
    predicted = sum(r['pred'] for r in rows) / n
    observed = sum(value(r) for r in rows) / n
    gap = observed - predicted
    sums = defaultdict(float)
    for r in rows:
        sums[cluster(r)] += value(r) - r['pred'] - gap
    g = len(sums)
    robust = math.sqrt(g / (g - 1) * sum(s * s for s in sums.values())) / n if g > 1 else 1.0
    binomial = math.sqrt(sum(r['pred'] * (1 - r['pred']) for r in rows)) / n
    return n, predicted, observed, gap, max(robust, binomial)


def hit(r):
    """The game's own verdict on the target: damage dealt (Server_ApplyPointDamage,
    Multicast_TakeDamage) or stopped by armour or god mode (Multicast_DamageBlocked, which is
    all that god mode raises)."""
    return 1 if r['hit'] or r['hurt'] or r['blocked'] else 0


def through_cover(r):
    return 1 if hit(r) and r.get('real') == 'world' else 0


def clear_hit(r):
    return hit(r) - through_cover(r)


def ray(r):
    return 1 if r['ray'] >= 0 else 0


def table(records):
    out = ['%-10s %-22s %5s %6s %6s %6s %7s %6s %6s %6s' %
           ('by', 'bucket', 'n', 'pred', 'obs', 'cover', 'gap', 'se', 'z', 'ray')]
    rows = [('all', 'all', records)]
    for name, key in DIMENSIONS:
        groups = defaultdict(list)
        for r in records:
            groups[key(r)].append(r)
        rows += [(name, k, groups[k]) for k in sorted(groups)]
    for name, bucket, group in rows:
        n, p, o, gap, se = stats(group, clear_hit)
        cover = sum(map(through_cover, group)) / n
        model = sum(map(ray, group)) / n
        out.append('%-10s %-22s %5d %5.1f%% %5.1f%% %5.1f%% %+6.1f%% %5.1f%% %+6.1f %5.1f%%' %
                   (name, bucket, n, 100 * p, 100 * (o + cover), 100 * cover, 100 * gap, 100 * se,
                    gap / se if se else 0, 100 * model))
    return '\n'.join(out), rows


def quantile(values, q):
    values = sorted(values)
    return values[min(int(q * len(values)), len(values) - 1)] if values else float('nan')


def diagnostics(records):
    out = []
    n = len(records)
    traced = [r for r in records if r['trace']]

    def share(rows, test):
        return '%d/%d (%.1f%%)' % (sum(map(test, rows)), len(rows), 100 * sum(map(test, rows)) / max(len(rows), 1))

    out.append('sent ray through the model\'s rectangles   %s' % share(records, lambda r: r['ray'] >= 0))
    out.append('sent ray (our trace) strikes the target    %s' % share(traced, lambda r: r['trace'].startswith('target')))
    out.append('game: target damaged or damage blocked     %s' % share(records, hit))
    out.append('  of which through cover (not modelled)    %s' % share(records, through_cover))
    out.append('  by event: point damage %d, took damage %d, blocked %d' % (
        sum(r['hit'] for r in records), sum(r['hurt'] for r in records), sum(r['blocked'] for r in records)))
    for god in sorted({r.get('god', 1) for r in records}):
        share_, count = agreement([r for r in records if r.get('god', 1) == god])
        out.append('game and trace agree, target %s: %.1f%% of %d' %
                   ('in god mode' if god else 'mortal', 100 * share_, count))
    both = [(ray(r), 1 if r['trace'].startswith('target') else 0) for r in traced if r['pellets'] == 1]
    out.append('sent line: in the model & strikes %d, model only %d, body only %d, neither %d' % (
        sum(1 for a, b in both if a and b), sum(1 for a, b in both if a and not b),
        sum(1 for a, b in both if b and not a), sum(1 for a, b in both if not a and not b)))
    spread = [r for r in records if r['gamesigma'] > 0.3 and r['echo'] >= 0 and r['pellets'] == 1]
    if spread:
        out.append('game spread on %d rounds, deg rms: broadcast %.2f, model %.2f' % (
            len(spread), math.sqrt(sum(r['echo'] ** 2 for r in spread) / len(spread)),
            math.sqrt(sum(2 * r['gamesigma'] ** 2 for r in spread) / len(spread))))
    echoes = [r['echo'] for r in records if r['echo'] >= 0]
    if echoes:
        out.append('broadcast line from sent line, deg: n=%d median %.3f p90 %.3f max %.3f' %
                   (len(echoes), quantile(echoes, 0.5), quantile(echoes, 0.9), max(echoes)))
    # Where the game reports an impact point: its line against what was sent.
    off = [math.hypot(r['actual'][0], r['actual'][1]) for r in records if r['hit']]
    if off:
        out.append('hit point from sent line, deg: n=%d median %.3f p90 %.3f max %.3f (model game sigma median %.3f)' %
                   (len(off), quantile(off, 0.5), quantile(off, 0.9), max(off),
                    quantile([r['gamesigma'] for r in records], 0.5)))
        out.append('shot trace start from the planned origin, cm: median %.1f p90 %.1f' % (
            quantile([r['startoff'] for r in records if r['hit']], 0.5),
            quantile([r['startoff'] for r in records if r['hit']], 0.9)))
    # Not used by the game for an AI's shot (it fires along the AI's cached trace): for interest.
    out.append('direction in the server call from planned, deg: max %.3f' % max((r['sentoff'] for r in records), default=0))
    others = defaultdict(int)
    for r in records:
        if r['others']:
            others[r['others']] += 1
    if others:
        out.append('rounds that damaged someone else: %s' % dict(others))
    bones = defaultdict(int)
    for r in records:
        if hit(r):
            bone = r['bone'] or (r['trace'].split(':', 1)[1] if r['trace'].startswith('target:') else '?')
            bones[bone] += 1
    out.append('hit bones: %s' % ', '.join('%s %d' % (b, c) for b, c in sorted(bones.items(), key=lambda x: -x[1])))
    out.append('strings: %d; shooters: %d; runs: %d; rounds: %d' % (
        len({cluster(r) for r in records}), len({(r['run'], r['sh']) for r in records}),
        len({r['run'] for r in records}), n))
    return '\n'.join(out)


def real_line(r):
    return 1 if r.get('real', '').startswith('target') else 0


def agreement(records):
    """Share of rounds where the game's verdict matches our own trace along the line(s) the
    game broadcast for the round (which include the spread it added), bullets through cover
    aside."""
    traced = [r for r in records if r.get('real') and not through_cover(r)]
    same = sum(1 for r in traced if hit(r) == real_line(r))
    return same / len(traced) if traced else 0.0, len(traced)


def check(rows, args, records):
    failures = []
    share, n = agreement(records)
    if n and share < args.agreement:
        failures.append('the game and our own trace agree on only %.1f%% of %d rounds' % (100 * share, n))
    if len(records) < args.min_rounds:
        failures.append('only %d rounds recorded, %d wanted' % (len(records), args.min_rounds))
    for name, bucket, group in rows:
        n, p, o, gap, se = stats(group, clear_hit)
        overall = name == 'all'
        if not overall and n < args.bucket_rounds:
            continue
        limit = max((3.0 if overall else 3.5) * se, args.gap if overall else args.bucket_gap)
        if abs(gap) > limit:
            failures.append('%s %s: predicted %.1f%%, observed %.1f%% along clear lines over %d rounds (limit %.1f points)' %
                            (name, bucket, 100 * p, 100 * o, n, 100 * limit))
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('logs', nargs='+')
    parser.add_argument('--assert', dest='check', action='store_true', help='exit 1 on disagreement')
    parser.add_argument('--min-rounds', type=int, default=1, help='records needed to pass')
    parser.add_argument('--gap', type=float, default=0.05, help='allowed overall gap (or 3 standard errors)')
    parser.add_argument('--bucket-gap', type=float, default=0.12, help='allowed gap in a bucket (or 3.5 SE)')
    parser.add_argument('--bucket-rounds', type=int, default=60, help='buckets smaller than this are not judged')
    parser.add_argument('--agreement', type=float, default=0.97,
                        help='share of rounds where the game and our trace must agree on hit or miss')
    parser.add_argument('--json', help='also write the records, one JSON object a line')
    args = parser.parse_args()

    records = load(args.logs)
    if not records:
        print('no shot records in %s' % ', '.join(args.logs))
        return 1
    if args.json:
        with open(args.json, 'w', encoding='utf-8') as out:
            for r in records:
                out.write(json.dumps(r) + '\n')
    text, rows = table(records)
    print(text)
    print()
    print(diagnostics(records))
    failures = check(rows, args, records)
    print()
    for failure in failures:
        print('DISAGREES  ' + failure)
    print('FAIL' if failures else 'PASS')
    return 1 if failures and args.check else 0


if __name__ == '__main__':
    sys.exit(main())

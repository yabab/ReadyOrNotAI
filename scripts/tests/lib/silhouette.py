"""The model's body rectangles against what a bullet would really strike, from the stage's
`scan` answers in neoai.log.

    python silhouette.py LOG [LOG ...] [--assert] [--fit] [--ini NeoAI.ini] [--save FILE]

A scan traces a grid of bullet-equivalent lines over a target. For each it reports the
share of the grid's cells struck and, the figure that matters, the chance of a hit for an
aim error of a given size centred on the model's own aim point: once with the real
silhouette, once with the model's. --fit searches the [body] sizes that bring the two
together. Standard library only.
"""
import argparse
import json
import math
import re
import sys
from collections import defaultdict

VIEW = re.compile(r'stage (\d+) item view (.*)$')
JOINTS = re.compile(r'stage (\d+) item joints (\S+)\s*$')
SAMPLES = re.compile(r'stage (\d+) item samples (\S+)\s*$')
ROW = re.compile(r'stage (\d+) item row (\d+) (\S+) (\S+)\s*$')
PARTS = ('head', 'torso', 'pelvis', 'arm', 'arm', 'leg', 'leg')   # [body] key of each part
SIGNS = (0, 0, 0, 1, -1, 1, -1)                                   # unmeasured: beside the middle
SIGMAS = (0.5, 1.0, 2.0, 4.0)                                     # degrees
# Agreement is required from 1 degree: no round of 1,890 recorded in staged fights had less
# than 0.96 degrees of error, so 0.5 is shown for interest only.
ASSERTED = (1.0, 2.0, 4.0)
DEG = 180 / math.pi


def load(paths):
    scans = []
    for run, path in enumerate(paths):
        open_scans = {}
        with open(path, encoding='utf-8-sig', errors='replace') as log:
            for line in log:
                found = VIEW.search(line.rstrip())
                if found:
                    values = dict(p.split('=', 1) for p in found.group(2).split() if '=' in p)
                    scan = {'run': run, 'rows': {}, 'role': values['role']}
                    for key in ('dist', 'facing', 'visible', 'step', 'wide', 'high'):
                        scan[key] = float(values[key])
                    for key in ('crouch', 'columns'):
                        scan[key] = int(values[key])
                    scan['height'] = int(values['rows'])
                    scan['aim'] = [float(v) for v in values['aim'].split(',')]
                    scan['parts'] = [[float(v) for v in p.split(',')] for p in values['parts'].split(';')]
                    open_scans[found.group(1)] = scan
                    continue
                found = JOINTS.search(line.rstrip())
                if found and found.group(1) in open_scans:
                    open_scans[found.group(1)]['joints'] = {
                        name: [float(v) for v in at.split(',')]
                        for name, at in (j.split(':') for j in found.group(2).split(';'))}
                    continue
                found = SAMPLES.search(line.rstrip())
                if found and found.group(1) in open_scans:
                    open_scans[found.group(1)].setdefault('samples', []).extend(
                        (int(part), *[float(v) for v in at.split(',')])
                        for part, at in (p.split(':') for p in found.group(2).split(';')))
                    continue
                found = ROW.search(line.rstrip())
                if found and found.group(1) in open_scans:
                    scan = open_scans[found.group(1)]
                    scan['rows'][int(found.group(2))] = (found.group(3), found.group(4))
                    if len(scan['rows']) == scan['height']:
                        scans.append(open_scans.pop(found.group(1)))
    return scans


def normal_cdf(x):
    return 0.5 * (1 + math.erf(x / math.sqrt(2)))


def prepare(scan):
    """Cell centres and, per error size, the probability of a shot landing in each column
    and row."""
    d, step = scan['dist'], scan['step']
    xs = [i * step - scan['wide'] for i in range(scan['columns'])]
    ys = [scan['high'] - j * step for j in range(scan['height'])]
    scan['yaw'] = [math.atan(x / d) * DEG for x in xs]
    scan['pitch'] = [math.atan(y / d) * DEG for y in ys]
    ax, ay = scan['aim']

    def weights(centres_cm, aim, sigma):
        out = []
        for c in centres_cm:
            low, high = math.atan((c - step / 2) / d) * DEG, math.atan((c + step / 2) / d) * DEG
            out.append(normal_cdf((high - aim) / sigma) - normal_cdf((low - aim) / sigma))
        return out

    scan['wx'] = {s: weights(xs, ax, s) for s in SIGMAS}
    scan['wy'] = {s: weights(ys, ay, s) for s in SIGMAS}
    scan['real'] = [mask(scan['rows'][j][0], '.#') for j in range(scan['height'])]
    scan['model'] = [mask(scan['rows'][j][1], '.') for j in range(scan['height'])]


def mask(row, empty):
    bits = 0
    for i, c in enumerate(row):
        if c not in empty:
            bits |= 1 << i
    return bits


def chance(scan, masks, sigma):
    wx, wy = scan['wx'][sigma], scan['wy'][sigma]
    total = 0.0
    for j, bits in enumerate(masks):
        row = 0.0
        while bits:
            low = bits & -bits
            row += wx[low.bit_length() - 1]
            bits ^= low
        total += row * wy[j]
    return total


def count(masks):
    return sum(bin(m).count('1') for m in masks)


def body_from_ini(path):
    body, section = {}, ''
    with open(path, encoding='utf-8-sig') as ini:
        for line in ini:
            line = line.split(';', 1)[0].strip()
            if line.startswith('['):
                section = line.strip('[]')
            elif section == 'body' and '=' in line:
                key, value = [p.strip() for p in line.split('=', 1)]
                body[key] = [float(v) for v in value.split(',')] if ',' in value else float(value)
    return body


def rectangles(scan, body):
    """The model's rectangles for a scan's view, as the core's Outline builds them."""
    d = scan['dist']
    turn = scan['facing'] / DEG
    facing, side = math.cos(turn), math.sin(turn)
    out = []
    for i, (visible, right, up) in enumerate(scan['parts']):
        if visible <= 0:
            continue
        name = PARTS[i] + ('_crouched' if scan['crouch'] else '')
        width, height = body[name][0], body[name][1]
        if PARTS[i] in ('torso', 'pelvis'):
            width = math.hypot(width * facing, width * body['side_depth'] * side)
        scale = math.sqrt(visible)
        angle = lambda cm: math.atan(cm / d) * DEG
        out.append((angle(right), angle(up), angle(0.5 * abs(width) * scale), angle(0.5 * abs(height) * scale)))
    return out


def raster(scan, body):
    masks = [0] * scan['height']
    for x, y, hw, hh in rectangles(scan, body):
        columns = 0
        for i, yaw in enumerate(scan['yaw']):
            if abs(yaw - x) <= hw:
                columns |= 1 << i
        if columns:
            for j, pitch in enumerate(scan['pitch']):
                if abs(pitch - y) <= hh:
                    masks[j] |= columns
    return masks


def errors(scans, body):
    """Sum of squared differences in hit chance between these sizes and the real shapes."""
    total = 0.0
    for scan in scans:
        model = raster(scan, body)
        for s in ASSERTED:
            total += (chance(scan, model, s) - scan['real_chance'][s]) ** 2
    return total / (len(scans) * len(ASSERTED))


def fit(scans, body, key_suffix):
    """Coordinate descent over the widths and heights of the parts, one stance at a time."""
    names = [n + key_suffix for n in ('head', 'torso', 'pelvis', 'arm', 'leg')]
    body = {k: (list(v) if isinstance(v, list) else v) for k, v in body.items()}
    best = errors(scans, body)
    for factor in (1.3, 1.15, 1.07, 1.03):
        improved = True
        rounds = 0
        while improved and rounds < 6:
            improved = False
            rounds += 1
            for name in names:
                for axis in (0, 1):
                    for change in (factor, 1 / factor):
                        was = body[name][axis]
                        body[name][axis] = was * change
                        now = errors(scans, body)
                        if now < best * 0.997:
                            best, improved = now, True
                            break
                        body[name][axis] = was
    return body, best


def visibility(s):
    return 'whole' if s['visible'] >= 0.85 else 'partly hidden' if s['visible'] >= 0.45 else 'mostly hidden'


def turned(s):
    f = abs(s['facing'])
    return 'facing' if f < 45 else 'side on' if f < 135 else 'back'


DIMENSIONS = (
    ('target', lambda s: s['role']),
    ('stance', lambda s: 'crouched' if s['crouch'] else 'standing'),
    ('visible', visibility),
    ('facing', turned),
    ('distance', lambda s: '<8 m' if s['dist'] < 800 else '8-14 m' if s['dist'] < 1400 else '14 m +'),
)


def measure(scans, body=None):
    """Per scan: real and model hit chance at each error size, areas and overlap. With
    `body`, the model is rebuilt from those sizes instead of as the DLL drew it."""
    for s in scans:
        model = raster(s, body) if body else s['model']
        s['m'] = model
        s['real_chance'] = {sigma: chance(s, s['real'], sigma) for sigma in SIGMAS}
        s['model_chance'] = {sigma: chance(s, model, sigma) for sigma in SIGMAS}
        s['overlap'] = count([a & b for a, b in zip(s['real'], model)])
        s['union'] = count([a | b for a, b in zip(s['real'], model)])
        s['real_cells'] = count(s['real'])
        s['model_cells'] = count(model)


def table(scans):
    out = ['%-9s %-14s %4s %6s %5s  %s' % ('by', 'bucket', 'n', 'area', 'IoU',
                                            '  '.join('sigma %-3g model/real' % s for s in SIGMAS))]
    rows = [('all', 'all', scans)]
    for name, key in DIMENSIONS:
        groups = defaultdict(list)
        for s in scans:
            groups[key(s)].append(s)
        rows += [(name, k, groups[k]) for k in sorted(groups)]
    for name, bucket, group in rows:
        n = len(group)
        area = sum(s['model_cells'] for s in group) / max(sum(s['real_cells'] for s in group), 1)
        iou = sum(s['overlap'] for s in group) / max(sum(s['union'] for s in group), 1)
        cells = ['%5.1f%% / %5.1f%%    ' % (100 * sum(s['model_chance'][x] for s in group) / n,
                                          100 * sum(s['real_chance'][x] for s in group) / n) for x in SIGMAS]
        out.append('%-9s %-14s %4d %6.2f %5.2f  %s' % (name, bucket, n, area, iou, '  '.join(cells)))
    return '\n'.join(out), rows


def check(rows, args, scans):
    failures = []
    if len(scans) < args.min_scans:
        failures.append('only %d scans, %d wanted' % (len(scans), args.min_scans))
    for name, bucket, group in rows:
        if name != 'all' and len(group) < 6:
            continue
        limit = args.gap if name == 'all' else args.bucket_gap
        for sigma in ASSERTED:
            gap = sum(s['model_chance'][sigma] - s['real_chance'][sigma] for s in group) / len(group)
            if abs(gap) > limit:
                failures.append('%s %s, sigma %g: the model says %+.1f points against the real shape (limit %.0f)' %
                                (name, bucket, sigma, 100 * gap, 100 * limit))
    scatter = sum(abs(s['model_chance'][x] - s['real_chance'][x]) for s in scans for x in ASSERTED) / (
        len(scans) * len(ASSERTED))
    print('mean absolute difference per scan and sigma: %.1f points' % (100 * scatter))
    if scatter > args.scatter:
        failures.append('mean absolute difference %.1f points (limit %.0f)' % (100 * scatter, 100 * args.scatter))
    return failures


# Which scan letters are which part; arms and legs are two of each.
LETTERS = (('head', 'H'), ('torso', 'T'), ('pelvis', 'P'), ('arm', 'aA'), ('leg', 'lL'))


def part_sizes(scans, body):
    """What each part of a wholly visible target measures: the area a bullet can strike it on
    and how far that reaches across and up, beside the [body] rectangle for it. Nearer parts
    hide farther ones, so a torso behind the arms measures smaller than it is."""
    out = ['', 'measured parts of wholly visible targets (area cm2, extent across x up in cm)',
           '%-16s %-10s %4s %6s %5s   %-9s %s' % ('part', 'seen from', 'n', 'area', 'sd', 'extent', '[body] w x h = area')]
    median = lambda v: sorted(v)[len(v) // 2] if v else 0
    for crouched in (0, 1):
        for view, wanted in (('front/back', lambda f: f < 30 or f > 150), ('side', lambda f: 60 < f < 120)):
            group = [s for s in scans if s['crouch'] == crouched and s['visible'] >= 0.97 and wanted(abs(s['facing']))]
            if not group:
                continue
            for part, letters in LETTERS:
                areas, across, upward = [], [], []
                for s in group:
                    for letter in letters:
                        cells = [(i, j) for j, (real, _) in s['rows'].items() for i, c in enumerate(real) if c == letter]
                        areas.append(len(cells) * s['step'] ** 2)
                        if cells:
                            across.append((max(i for i, _ in cells) - min(i for i, _ in cells) + 1) * s['step'])
                            upward.append((max(j for _, j in cells) - min(j for _, j in cells) + 1) * s['step'])
                mean = sum(areas) / len(areas)
                sd = math.sqrt(sum((a - mean) ** 2 for a in areas) / len(areas))
                name = part + ('_crouched' if crouched else '')
                size = '%3.0f x %3.0f = %5.0f' % (body[name][0], body[name][1], body[name][0] * body[name][1]) if body else ''
                out.append('%-16s %-10s %4d %6.0f %5.0f   %3.0f x %-3.0f %s' %
                           (name, view, len(group), mean, sd, median(across), median(upward), size))
    return '\n'.join(out)


def replica(scans, body):
    """How well this file's copy of the core's rectangles matches what the DLL drew."""
    same = total = 0
    for s in scans:
        mine = raster(s, body)
        differ = count([a ^ b for a, b in zip(mine, s['model'])])
        same += s['columns'] * s['height'] - differ
        total += s['columns'] * s['height']
    return same / total


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('logs', nargs='+')
    parser.add_argument('--assert', dest='check', action='store_true', help='exit 1 on disagreement')
    parser.add_argument('--min-scans', type=int, default=1)
    parser.add_argument('--gap', type=float, default=0.04, help='allowed mean difference overall')
    parser.add_argument('--bucket-gap', type=float, default=0.08, help='allowed mean difference in a bucket')
    parser.add_argument('--scatter', type=float, default=0.09, help='allowed mean absolute difference per scan')
    parser.add_argument('--ini', help='NeoAI.ini whose [body] sizes to use (the model as that file would draw it)')
    parser.add_argument('--fit', action='store_true', help='search the [body] sizes that fit the scans')
    parser.add_argument('--save', help='write the scans as JSON lines')
    args = parser.parse_args()

    scans = load(args.logs)
    if not scans:
        print('no scans in %s' % ', '.join(args.logs))
        return 1
    if args.save:
        with open(args.save, 'w', encoding='utf-8') as out:
            for s in scans:
                out.write(json.dumps(s) + '\n')
    for s in scans:
        prepare(s)
    body = body_from_ini(args.ini) if args.ini else None
    measure(scans, body)
    print('%d scans%s' % (len(scans), ', model sizes from %s' % args.ini if args.ini else ''))
    if body:
        print('cells where this copy of the rectangles agrees with the DLL\'s drawing: %.2f%%' %
              (100 * replica(scans, body)))
    text, rows = table(scans)
    print(text)
    print(part_sizes(scans, body))
    failures = check(rows, args, scans)
    for failure in failures:
        print('DISAGREES  ' + failure)
    print('FAIL' if failures else 'PASS')

    if args.fit:
        if not args.ini:
            parser.error('--fit needs --ini for the starting sizes')
        for suffix, crouched in (('', 0), ('_crouched', 1)):
            group = [s for s in scans if s['crouch'] == crouched]
            if not group:
                continue
            before = errors(group, body)
            fitted, after = fit(group, body, suffix)
            print('\n%s: rms difference %.1f -> %.1f points over %d scans' %
                  ('crouched' if crouched else 'standing', 100 * math.sqrt(before), 100 * math.sqrt(after),
                   len(group)))
            for name in ('head', 'torso', 'pelvis', 'arm', 'leg'):
                v = fitted[name + suffix]
                print('%s%s = %.0f, %.0f, %g, %g' % (name, suffix, v[0], v[1], v[2], v[3]))
    return 1 if failures and args.check else 0


if __name__ == '__main__':
    sys.exit(main())

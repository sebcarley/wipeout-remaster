#!/usr/bin/env python3
"""Tunnels the enclosure bake may read as open air (XL_REMASTER.md, 25 Oct).

The bake looks 28.6 m up for a roof. Valparaiso's timbered tunnel has its roof
higher, so it read as open air and at night was exposed for the moonlit sky
(CLAUDE.md, the night tunnel glare). This bakes a circuit twice - at the
default reach and at a longer one - and lists the runs of three or more
sections that are enclosed only at the longer reach, with the shortest reach
that encloses each, so a pack's `enclosure_range_m` can be chosen from data.

    python3 test/tunnelcheck.py --xl 3            # a 2097 circuit (race order)
    python3 test/tunnelcheck.py --circuit 4       # one of this game's
    python3 test/tunnelcheck.py --wo3 2           # a WipEout 3 circuit (race order)
    python3 test/tunnelcheck.py --xl 7 --reach 43 57 86 100

A run is reported with its section numbers (the HUD's lap order) and the
enclosed count at each reach. Long reaches enclose open ground under cliffs and
canopy too, so read the list against the circuit: a candidate is a place, not
a verdict. Standard library only.
"""
import argparse
import os
import re
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import harness

ENCLOSED = 0.85   # race.c's and the light shafts' "enclosed"


def bake(env, reach_m, out):
    env = dict(env)
    env['WIPEOUT_BAKE_DEBUG'] = '1'
    env['WIPEOUT_REMASTER'] = '1'
    if reach_m:
        env['WIPEOUT_ENCLOSURE_RANGE'] = str(int(reach_m * 140))   # world units, 140 a metre
    tag = 'r%d' % (reach_m or 0)
    harness.run(out, tag, env, [0.5], 1 / 60, quit_after=1.0)
    text = open(os.path.join(out, tag + '.log'), errors='replace').read()
    sections = {}
    for m in re.finditer(r'enclosure: section\s+(\d+) num\s+(\d+)\s+cos ([0-9.]+)', text):
        sections[int(m.group(1))] = (int(m.group(2)), float(m.group(3)))
    return sections


def runs(indices):
    out, run = [], []
    for i in sorted(indices):
        if run and i != run[-1] + 1:
            out.append(run)
            run = []
        run.append(i)
    if run:
        out.append(run)
    return [r for r in out if len(r) >= 3]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument('--xl', type=int, help="a 2097 circuit, 1-8 in 2097's race order")
    g.add_argument('--circuit', type=int, help="one of this game's circuits, 0-6")
    g.add_argument('--wo3', type=int, help="a WipEout 3 circuit, 1-8 in its race order (race.c's wo3_tracks)")
    ap.add_argument('--reach', type=float, nargs='+', default=[43, 57, 86, 100], help='longer reaches to try, metres')
    a = ap.parse_args()

    if a.xl:
        env = {'WIPEOUT_XL_TRACK': str(a.xl)}
    elif a.wo3:
        env = {'WIPEOUT_WO3_TRACK': str(a.wo3), 'WIPEOUT_XL_TRACK': '0'}
    else:
        env = {'WIPEOUT_CIRCUIT': str(a.circuit), 'WIPEOUT_XL_TRACK': '0'}
    with tempfile.TemporaryDirectory() as out:
        base = bake(env, 0, out)
        longer = {r: bake(env, r, out) for r in a.reach}

    enclosed = lambda s: {i for i, (_, c) in s.items() if c >= ENCLOSED}
    e0 = enclosed(base)
    print("the circuit's own reach (28.6 m unless its pack sets one): %d of %d sections enclosed" % (len(e0), len(base)))
    for r in a.reach:
        print('%5.0f m: %d enclosed' % (r, len(enclosed(longer[r]))))
    top = max(a.reach)
    found = runs(enclosed(longer[top]) - e0)
    if not found:
        print('no run of three or more sections is enclosed only at a longer reach')
        return
    print('\nruns enclosed only past its own reach (index = file order; num = lap order):')
    for run in found:
        first = next((r for r in sorted(a.reach) if all(i in enclosed(longer[r]) for i in run)), None)
        nums = [base[i][0] for i in run]
        print('  sections %d-%d (num %d-%d), %d long: enclosed from %s' % (
            run[0], run[-1], min(nums), max(nums), len(run), '%.0f m' % first if first else 'partly, at %.0f m' % top))


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""THE LOW-SUN VIEWS (LIGHT_POLISH.md step 0): one fixed set of frames so
every lighting change is judged before and after on the same pictures.

For each circuit and sun: a CINEMATIC lap flown by PILOT+ (a clean, repeatable
line; the simulation is exact at the pinned tick), a shot every 3 s, plus four
parked views looking out across the circuit (WIPEOUT_LOOK at four bearings,
from a stopped ship on the grid), each run with its own log beside it.

	python3 test/lightviews.py <out> [--tag T] [--circuits 1,4] [--suns 0,2]
	        [--env K=V ...] [--binary PATH] [--laps-only | --looks-only]

Default: Karbonis (1) at the MORNING (0) and EVENING (2) suns. Shots land in
<out>/<tag>-c<circuit>-s<sun>-lap/ and -look/. Compare two tags with
test/sheet.py or test/pngcmp.py. Runs go on the screen test/screen.txt names,
two games at a time.
"""
import sys, os, argparse, threading
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import harness

LAP_TIMES = [3 * i for i in range(1, 16)]          # GO+3 .. GO+45 s
LOOKS = [(0, 4), (90, 4), (180, 4), (270, 4)]       # bearing, elevation
LOOK_AT = 22.0                                       # the LOOK camera waits out a race's first seconds


def base(circuit, sun, extra):
	e = {
		'WIPEOUT_CIRCUIT': str(circuit), 'WIPEOUT_REMASTER': '2', 'WIPEOUT_SUN': str(sun),
		'WIPEOUT_SPARKS': '0',
	}
	e.update(extra)
	return e


def lap(out, tag, circuit, sun, extra, binary):
	e = base(circuit, sun, extra)
	e.update({'WIPEOUT_AUTOPILOT_PRO': '3', 'WIPEOUT_AUTO_DRIVE': '1'})
	harness.run(os.path.join(out, '%s-c%d-s%d-lap' % (tag, circuit, sun)), tag, e, LAP_TIMES, 1 / 60,
	            binary=binary, headless=4)


def looks(out, tag, circuit, sun, extra, binary):
	for b, el in LOOKS:
		e = base(circuit, sun, extra)
		e.update({'WIPEOUT_NO_THRUST': '1', 'WIPEOUT_AUTO_DRIVE': '0', 'WIPEOUT_LOOK': '%d,%d' % (b, el)})
		harness.run(os.path.join(out, '%s-c%d-s%d-look' % (tag, circuit, sun)), '%s-b%03d' % (tag, b), e,
		            [LOOK_AT], 1 / 60, binary=binary, headless=8)


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('out')
	ap.add_argument('--tag', default='v')
	ap.add_argument('--circuits', default='1')
	ap.add_argument('--suns', default='0,2')
	ap.add_argument('--env', action='append', default=[])
	ap.add_argument('--binary', default=harness.BIN)
	ap.add_argument('--laps-only', action='store_true')
	ap.add_argument('--looks-only', action='store_true')
	a = ap.parse_args()
	extra = dict(kv.split('=', 1) for kv in a.env)
	jobs = []
	for c in [int(x) for x in a.circuits.split(',')]:
		for s in [int(x) for x in a.suns.split(',')]:
			if not a.looks_only:
				jobs.append((lap, c, s))
			if not a.laps_only:
				jobs.append((looks, c, s))
	# Two games at a time.
	for i in range(0, len(jobs), 2):
		ts = [threading.Thread(target=f, args=(a.out, a.tag, c, s, extra, a.binary)) for f, c, s in jobs[i:i + 2]]
		[t.start() for t in ts]
		[t.join() for t in ts]


if __name__ == '__main__':
	main()

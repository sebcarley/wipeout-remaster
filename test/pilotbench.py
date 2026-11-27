#!/usr/bin/env python3
"""PILOT_PLUS.md's bench: how each autopilot drives, as numbers.

Time trials (Rapier, alone) and races (12 ships, three seeds a difficulty) on
six circuits, four at a time in 320x180 windows on the laptop, muted, at a
0.05 tick. Stock tier: the simulation does not read the picture.

	python3 test/pilotbench.py tt   --drivers 0,1,2,3
	python3 test/pilotbench.py race --drivers 2,3 --diffs 0,1,2 --seeds 3
	python3 test/pilotbench.py tt   --drivers 3 --all            all 23 circuits
	python3 test/pilotbench.py tt   --drivers 3 --env WIPEOUT_PILOT_ROAD=0

Drivers: 0 the classic autopilot, 1 PRO, 2 PILOT, 3 PILOT+.
Standard library only.
"""
import sys, os, re, argparse
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, BIN
from showcase_mixup import (WO1, XL, WO3, ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR,
	TALON, SAGARMATHA, VALPARAISO, PHENITIA, GARE, ODESSA, VOSTOK, SPILSKINANKE,
	PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR)

SIX = [('Arridos', ARRIDOS), ('Altima', ALTIMA), ('Karbonis', KARBONIS), ('Gare', GARE),
	('Spilskinanke', SPILSKINANKE), ('Manor Top', MANOR)]
REST = [('Terramax', TERRAMAX), ('Korodera', KORODERA), ('Silverstream', SILVERSTREAM), ('Firestar', FIRESTAR),
	('Talon', TALON), ('Sagarmatha', SAGARMATHA), ('Valparaiso', VALPARAISO), ('Phenitia', PHENITIA),
	('Odessa', ODESSA), ('Vostok', VOSTOK), ('Porto Kora', PORTO), ('Mega Mall', MEGAMALL), ('Sampa Run', SAMPA),
	('Hi-Fumii', HIFUMII), ('Stanza', STANZA), ('Terminal', TERMINAL), ('P-Mar', PMAR)]
DRIVERS = {0: 'classic', 1: 'PRO', 2: 'PILOT', 3: 'PILOT+'}
DIFFS = {0: 'EASY', 1: 'MEDIUM', 2: 'HARD', 3: 'ULTRA'}


def env_of(where, driver, race, diff, seed, cls, extra):
	game, index = where
	env = {
		'WIPEOUT_RENDERER': 1, 'WIPEOUT_REMASTER': 0,
		'WIPEOUT_CIRCUIT': index if game == WO1 else 0,
		'WIPEOUT_XL_TRACK': index if game == XL else 0,
		'WIPEOUT_WO3_TRACK': index if game == WO3 else 0,
		'WIPEOUT_CLASS': cls, 'WIPEOUT_SEED': seed,
		'WIPEOUT_RACE_TYPE': 1 if race else 2,
		'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': driver,
		'WIPEOUT_XL_IMMORTAL': 1, 'WIPEOUT_MUTE': 1, 'WIPEOUT_NO_VSYNC': 1,
		'WIPEOUT_WEAPON_DEBUG': 1, 'WIPEOUT_PILOT_DEBUG_DT': 1000,
		'WIPEOUT_TIMEOUT': 1200, 'WIPEOUT_QUIT_AT_FINISH': 1, 'WIPEOUT_WINDOW': '320x180',
		'WIPEOUT_HUD_AUTOPILOT': 0,
		'WIPEOUT_RIDE_DEBUG': 1, 'WIPEOUT_LANDING_DEBUG': 1,
	}
	if race:
		env.update({'WIPEOUT_GRID': 12, 'WIPEOUT_AI_DIFFICULTY': diff, 'WIPEOUT_AI_WEAPONS': 1,
			'WIPEOUT_EXTRA_WEAPONS': 1, 'WIPEOUT_RIVALS': 1, 'WIPEOUT_PRO_PLAYER': 1})
	env.update(extra)
	return env


def read(out, tag):
	"""(race seconds, place, field, wall hits, airbrake %, lifted %, speed % of
	top, rescues), or None with no finish."""
	try:
		log = open(os.path.join(out, tag + '.log'), errors='replace').read()
	except OSError:
		return None
	f = re.search(r'FINISH at GO\+([0-9.]+)s, place (\d+) of (\d+)', log)
	if not f:
		return None
	d = re.findall(r'drivestat: t=\d+ wall hits (\d+), airbrake on ([0-9.]+)% of steps, section -?\d+(?:, lifted ([0-9.]+)%, speed ([0-9.]+)% of top)?', log)
	hits, brake, lifted, vs = (int(d[-1][0]), float(d[-1][1]), float(d[-1][2] or 0), float(d[-1][3] or 0)) if d else (0, 0, 0, 0)
	# The ride (PILOT_PITCH.md): floor contacts and bounces from the last
	# ridestat line (they are running totals), spells in the air longer than
	# 0.1 s, and the nose's mean attitude against the road.
	rs = re.findall(r'ridestat: .*?reversals (\d+), bottomed (\d+), sections -?\d+(?:, nose ([-+0-9.]+) deg)?', log)
	floor, bounce, nose = (int(rs[-1][1]), int(rs[-1][0]), float(rs[-1][2] or 0)) if rs else (0, 0, 0)
	air = len(re.findall(r'^landing: touchdown', log, re.M))
	return (float(f.group(1)), int(f.group(2)), int(f.group(3)), hits, brake, lifted, vs,
		len(re.findall(r'^rescue: ', log, re.M)), floor, bounce, air, nose)


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('mode', choices=['tt', 'race'])
	ap.add_argument('--drivers', default='0,1,2')
	ap.add_argument('--diffs', default='0,1,2')
	ap.add_argument('--seeds', type=int, default=3)
	ap.add_argument('--cls', type=int, default=1)
	ap.add_argument('--all', action='store_true', help='all 23 circuits')
	ap.add_argument('--only', default='', help='circuit names containing this')
	ap.add_argument('--env', action='append', default=[], help='K=V on every run')
	ap.add_argument('--out', default='')
	ap.add_argument('--binary', default=BIN)
	ap.add_argument('--jobs', type=int, default=4)
	ap.add_argument('--dials', default='', help='WIPEOUT_PILOT_PACE_MULT values to sweep, e.g. 1.0,1.1,1.2,1.3')
	ap.add_argument('--draw', action='store_true', help='draw every frame (default: headless, one frame in 30)')
	a = ap.parse_args()
	extra = dict(e.split('=', 1) for e in a.env)
	out = a.out or os.path.join(os.environ.get('TMPDIR', '/tmp'), 'pilotbench')
	circuits = SIX + (REST if a.all else [])
	if a.only:
		circuits = [c for c in SIX + REST if any(o.strip().lower() in c[0].lower() for o in a.only.split(','))]
	drivers = [int(x) for x in a.drivers.split(',')]
	dials = [float(x) for x in a.dials.split(',')] if a.dials else [None]
	jobs = []
	for name, where in circuits:
		for dr in drivers:
			for dial in (dials if dr >= 2 else [None]):
				if a.mode == 'tt':
					jobs.append((name, where, dr, 0, 1, dial))
				else:
					for diff in [int(x) for x in a.diffs.split(',')]:
						for k in range(a.seeds):
							jobs.append((name, where, dr, diff, 300 + 17 * k, dial))

	def one(j):
		name, where, dr, diff, seed, dial = j
		tag = '%s-%s-c%d-d%d-%s-s%d' % (a.mode, name.lower().replace(' ', ''), a.cls, dr, DIFFS[diff].lower(), seed)
		ex = dict(extra)
		if dial is not None:
			tag += '-x%g' % dial
			ex['WIPEOUT_PILOT_PACE_MULT'] = dial
		try:
			run(out, tag, env_of(where, dr, a.mode == 'race', diff, seed, a.cls, ex), [], 0.05,
				quit_after=1100, binary=a.binary, screen_word='laptop', headless=0 if a.draw else 30)
		except Exception as e:
			print('    %s: %s' % (tag, e), flush=True)
		return j, read(out, tag)

	with ThreadPoolExecutor(a.jobs) as ex:
		rows = list(ex.map(one, jobs))
	print()
	if a.mode == 'tt':
		print('%-13s %-12s %8s %6s %7s %7s %7s %4s %6s %6s %5s %6s' % ('circuit', 'driver', 'race s', 'walls', 'brake%', 'lift%', 'speed%', 'resc', 'floor', 'bounce', 'air', 'nose'))
		for (name, where, dr, diff, seed, dial), r in rows:
			dn = DRIVERS[dr] + ('' if dial is None else ' x%g' % dial)
			if r is None:
				print('%-13s %-12s NO FINISH' % (name, dn))
				continue
			print('%-13s %-12s %8.1f %6d %7.1f %7.1f %7.1f %4d %6d %6d %5d %+6.2f' % (name, dn, r[0], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11]))
		tot = {}
		for (name, where, dr, diff, seed, dial), r in rows:
			if r:
				t = tot.setdefault((dr, dial), [0, 0, 0, 0, 0, 0, 0])
				t[0] += r[0]; t[1] += r[3]; t[2] += r[7]; t[3] += 1; t[4] += r[8]; t[5] += r[9]; t[6] += r[10]
		print()
		for (dr, dial), t in tot.items():
			print('%-12s total %8.1f s, walls %d, rescues %d, floor %d, bounces %d, air %d, %d finished' % (DRIVERS[dr] + ('' if dial is None else ' x%g' % dial), t[0], t[1], t[2], t[4], t[5], t[6], t[3]))
		return
	print('%-13s %-8s %-7s %-14s %6s %7s %7s %4s' % ('circuit', 'driver', 'rivals', 'places', 'mean', 'walls', 'speed%', 'resc'))
	means = {}
	for name, where in circuits:
		for dr in drivers:
			for dial in (dials if dr >= 2 else [None]):
				for diff in [int(x) for x in a.diffs.split(',')]:
					rs = [r for (n, w, d, df, s, dl), r in rows if n == name and d == dr and df == diff and dl == dial]
					ok = [r for r in rs if r]
					if not ok:
						print('%-13s %-12s %-7s NO FINISH' % (name, DRIVERS[dr], DIFFS[diff]))
						continue
					mean = sum(r[1] for r in ok) / len(ok)
					means.setdefault((dr, dial or 0, diff), []).append(mean)
					print('%-13s %-12s %-7s %-14s %6.1f %7.0f %7.1f %4d%s' % (name, DRIVERS[dr] + ('' if dial is None else ' x%g' % dial), DIFFS[diff],
						' '.join(str(r[1]) for r in ok), mean, sum(r[3] for r in ok) / len(ok), sum(r[6] for r in ok) / len(ok),
						sum(r[7] for r in ok), '' if len(ok) == len(rs) else '  (%d no finish)' % (len(rs) - len(ok))))
	print()
	for (dr, dial, diff), v in sorted(means.items()):
		print('%-8s x%-5g %-7s mean place %.1f over %d circuits' % (DRIVERS[dr], dial or 1, DIFFS[diff], sum(v) / len(v), len(v)))


if __name__ == '__main__':
	main()

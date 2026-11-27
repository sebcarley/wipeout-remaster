#!/usr/bin/env python3
"""THE RIVAL SWEEP (PILOT_DIFFICULTY.md): how the difficulty tiers race with
rivals on the PILOT, headless, ten games at a time.

	python3 test/rivalsweep.py tiers  OUT [--binary B] [--env K=V ...]
	    the four tiers x Arridos, Altima, Karbonis x nine seeds (108 races)
	python3 test/rivalsweep.py turns  OUT [...]
	    the four tiers x Manor Top, Spilskinanke, Silverstream x six seeds
	    (72 races): where PILOT_TURNS.md's drops and branches reach
	python3 test/rivalsweep.py all23  OUT [...]
	    MEDIUM on all 23 circuits x three seeds (69 races)
	python3 test/rivalsweep.py read   OUT
	    the tables again from OUT's logs

The player is the plain PILOT (driver 2) - the acceptance's "decent player" -
on MEDIUM's catch-up rules, EXTRA WEAPONS and STANDARD AI WEAPONS, under the
harness's WIPEOUT_RIVAL_PILOT=5 (as RIVAL FLYING > PILOT sets it in the game).
Each table prints the player's mean place, the rivals' wall contacts a race,
rescues, rivals on PILOT+ at once, and for all23 how far each race's best and
third rival finish from the player (sections; eliminated ships marked).

About 6 minutes for tiers, 4 for all23, on the M5. Ten games at once is the author's
limit (20 Nov); the harness's flock enforces it.
"""
import argparse, collections, glob, os, re, sys
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
os.environ.setdefault('WIPEOUT_HARNESS_MAX_GAMES', '10')
import harness
from harness import run, BIN
import showcase_mixup as M
from pilotbench import env_of, SIX, REST

TIERS = ['EASY', 'MEDIUM', 'HARD', 'ULTRA']


def jobs_for(mode):
	if mode == 'tiers':
		return [('tiers', c, getattr(M, c), d, sd) for d in range(4)
		        for c in ('ARRIDOS', 'ALTIMA', 'KARBONIS') for sd in range(302, 311)]
	if mode == 'turns':
		# The circuits PILOT_TURNS.md changed (22 Nov): drops into turns and
		# Silverstream's branches. Six seeds.
		return [('turns', c, getattr(M, c), d, sd) for d in range(4)
		        for c in ('MANOR', 'SPILSKINANKE', 'SILVERSTREAM') for sd in range(302, 308)]
	return [('all23', n.replace(' ', '').upper(), circ, 1, sd) for n, circ in SIX + REST for sd in (302, 303, 304)]


def races(out, sub):
	for f in sorted(glob.glob(os.path.join(out, sub, '*.log'))):
		t = open(f, errors='replace').read()
		name = os.path.basename(f)[:-4]
		c, d = name.split('-d')[0], int(name.split('-d')[1].split('-')[0])
		m = re.search(r'FINISH at GO\+([\d.]+)s, place (\d+)', t)
		ev = sorted((float(a), 1 if b.startswith('takes') else -1)
		            for a, b in re.findall(r'rivalpilot: t=([\d.]+) p\d+ (takes the PILOT|back to its path)', t))
		end = float(m.group(1)) if m else (ev[-1][0] if ev else 0.0)
		n = last = acc = 0.0
		for tm, de in ev:
			if tm > end:
				break
			acc += n * (tm - last)
			last, n = tm, n + de
		acc += n * max(end - last, 0.0)
		order = re.search(r'FINISH order \(result \d+\): (.*)', t)
		gaps, elim = [], 0
		if order:
			ent = re.findall(r'\d+:p(\d+)(x?)/(\d+)/lap', order.group(1))
			me = [int(s) for p, x, s in ent if p == '0']
			if me:
				gaps = sorted((int(s) - me[0] for p, x, s in ent if p != '0'), reverse=True)
			elim = sum(1 for p, x, s in ent if x)
		yield {'circuit': c, 'tier': d, 'place': int(m.group(2)) if m else None,
		       'contacts': len(re.findall(r'^rivalwall:', t, re.M)), 'rescues': len(re.findall(r'^rescue:', t, re.M)),
		       'on_pilot': acc / end if end else 0.0, 'gaps': gaps, 'elim': elim}


def report(out):
	for sub in ('tiers', 'turns', 'all23'):
		rows = [r for r in races(out, sub) if r['place']]
		if not rows:
			continue
		print('== %s, %d races' % (sub, len(rows)))
		by = collections.defaultdict(list)
		for r in rows:
			by[(r['tier'], r['circuit'])].append(r)
		if sub in ('tiers', 'turns'):
			for d in range(4):
				rr = [r for r in rows if r['tier'] == d]
				if not rr:
					continue
				per = '  '.join('%s %.2f (%d contacts)' % (c[:4], sum(x['place'] for x in v) / len(v), sum(x['contacts'] for x in v) / len(v))
				                for (dd, c), v in sorted(by.items()) if dd == d)
				print('%-6s mean place %.2f | %s | rescues %d | on PILOT+ %.1f' % (TIERS[d], sum(r['place'] for r in rr) / len(rr), per,
					sum(r['rescues'] for r in rr), sum(r['on_pilot'] for r in rr) / len(rr)))
		else:
			for (d, c), v in sorted(by.items(), key=lambda kv: kv[0][1]):
				print('%-13s places %-9s contacts %-12s best/3rd rival %s  eliminated %d' % (c, ' '.join(str(x['place']) for x in v),
					' '.join(str(x['contacts']) for x in v),
					' '.join('%+d/%+d' % (x['gaps'][0], x['gaps'][2]) if len(x['gaps']) > 2 else '-' for x in v), sum(x['elim'] for x in v)))
			print('mean place %.2f, contacts a race %.0f, on PILOT+ %.1f' % (sum(r['place'] for r in rows) / len(rows),
				sum(r['contacts'] for r in rows) / len(rows), sum(r['on_pilot'] for r in rows) / len(rows)))


def main():
	ap = argparse.ArgumentParser(description='The rival sweep.')
	ap.add_argument('mode', choices=['tiers', 'turns', 'all23', 'read'])
	ap.add_argument('out')
	ap.add_argument('--binary', default=BIN)
	ap.add_argument('--env', action='append', default=[], help='K=V on every race')
	ap.add_argument('--driver', type=int, default=2, help='the player: 2 the PILOT (default), 3 PILOT+')
	ap.add_argument('--cls', type=int, default=1, help='0 Venom, 1 Rapier (default)')
	a = ap.parse_args()
	if a.mode != 'read':
		extra = {'WIPEOUT_RIVAL_PILOT': 5}
		extra.update(dict(e.split('=', 1) for e in a.env))

		def one(j):
			sub, c, circ, d, sd = j
			run(os.path.join(a.out, sub), '%s-d%d-%d' % (c, d, sd), env_of(circ, a.driver, True, d, sd, a.cls, extra), [], 0.05,
			    quit_after=1100, binary=a.binary, screen_word='laptop', headless=30)
		with ThreadPoolExecutor(10) as ex:
			list(ex.map(one, jobs_for(a.mode)))
	report(a.out)


if __name__ == '__main__':
	main()

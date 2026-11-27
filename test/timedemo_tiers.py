#!/usr/bin/env python3
"""THE TIERS TIMEDEMO (CINEMATIC_FPS.md section 6, 24 Oct): the race timedemo's
race - no mayhem, MEDIUM AI, the player held in fourth by PRO autopilot, three
five-hour clock steps - once per RENDER SCALE row, every circuit, Venom and
Rapier, so one run shows what QUALITY, BALANCED, PERFORMANCE and ARCADE each
cost in the CINEMATIC look. The rows are a ladder (render_metal.m,
cine_ladder): the scene's size, and from BALANCED the air's shadow at half its
points, from PERFORMANCE the shadow chain at half the scene and no chaser's
lamp shadow, and ARCADE with no occlusion, air, beams, mirror, lens or lamp
shadows (the sun's shadow stays: without it the noon canyon read as another
time of day).

    python3 test/timedemo_tiers.py [--rows quality,balanced,performance,arcade]
        [--only <circuit>] [--venom | --rapier] [--steps N] [--quit-at s] [--mute]

Output in timedemo-tiers-<date>/: a frame log and a log per race, and
summary.txt - fps and 1% low per circuit and class, one table per row, and a
last table of rows against circuits. The races run class by class, circuit by
circuit, every row of one circuit back to back. Reads test/screen.txt for the screen (the
MSI fullscreen is the verdict; the laptop pins at its refresh). Needs the
Release build. Four rows of fourteen races is about an hour; --rows and
--quit-at cut it.
"""
import sys, os, re, time, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, screen
from timedemo import BIN, CIRCUITS, TEAMS, PILOTS, PHOTOREAL, MORNING, view_keys
from timedemo_cinematic import CLASSES, RACE_S
from timedemo_race import race_scrub, HOLD_RANK

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# The VISUALS step, by its name (main_menu.c order).
ROWS = [('flatout', 0), ('racepace', 1), ('showroom', 2), ('photofinish', 3)]


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('--rows', default='flatout,racepace,showroom,photofinish', help='which rows, in order')
	ap.add_argument('--output-res', type=int, default=0, help='RESOLUTION row: 0 desktop, 1 1080p, 2 720p, 3 576p, 4 540p')
	ap.add_argument('--only', default=None, help='one circuit by name')
	ap.add_argument('--venom', action='store_true')
	ap.add_argument('--rapier', action='store_true')
	ap.add_argument('--steps', type=int, default=3, help='clock steps of five hours (0 none)')
	ap.add_argument('--quit-at', type=float, default=None, help='end every race this many seconds after GO')
	ap.add_argument('--mute', action='store_true')
	a = ap.parse_args()
	if not os.path.exists(BIN):
		sys.exit('No build at %s' % BIN)
	rows = [(n, v) for n, v in ROWS if n in [x.strip().lower() for x in a.rows.split(',')]]
	if not rows:
		sys.exit('No such row: ' + a.rows)
	classes = [c for c in CLASSES if not (a.venom and c[0] == 1) and not (a.rapier and c[0] == 0)]
	races = [(c, n, k, cn) for c, n in CIRCUITS for k, cn in classes
	         if not a.only or n.lower() == a.only.lower()]
	if not races:
		sys.exit('Nothing to race: check --only')
	# The author's order (24 Oct): a class, then a circuit, then every row of it -
	# Altima Venom QUALITY, BALANCED, PERFORMANCE..., Karbonis Venom..., then
	# the Rapier races - so each circuit's rows run back to back in one
	# thermal state and read as a ladder.
	plan = [(rn, rv, c, n, k, cn) for k, cn in classes for c, n in CIRCUITS
	        if (c, n, k, cn) in races for rn, rv in rows]
	out = os.path.join(REPO, time.strftime('timedemo-tiers-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	minutes = sum((a.quit_at or RACE_S[k][c]) * 1.3 for rn, rv, c, n, k, cn in plan) / 60.0
	print('TIERS TIMEDEMO - %d races (%s), held in %s, on the %s - about %.0f minutes. Leave it running.'
	      % (len(plan), ', '.join(rn.upper() for rn, rv in rows), '4th' if HOLD_RANK == 4 else '%dth' % HOLD_RANK,
	         'MSI fullscreen' if screen() == 'msi' else 'laptop screen', minutes), flush=True)
	t_all = time.time()
	results = []
	for i, (rn, rv, c, name, k, cname) in enumerate(plan):
		tag = '%02d-%s-%s-%s' % (i + 1, rn, name.lower(), cname.lower())
		j = races.index((c, name, k, cname))
		pilot = (j % 4) * 2 + (j // 4) % 2
		race_s = RACE_S[k][c]
		scrub, steps, every = race_scrub(race_s, a.steps)
		print('\n[%d/%d] %s - %s - %s - %s, %s'
		      % (i + 1, len(plan), rn.upper(), name.upper(), cname.upper(), TEAMS[pilot // 2],
		         ('%d steps every %.1f s' % (steps, every)) if steps else 'the morning sun throughout'), flush=True)
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_SUN': MORNING, 'WIPEOUT_VISUALS': rv, 'WIPEOUT_OUTPUT_RES': a.output_res,
			'WIPEOUT_CIRCUIT': c, 'WIPEOUT_CLASS': k, 'WIPEOUT_PILOT': pilot,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 1,
			'WIPEOUT_HOLD_RANK': HOLD_RANK,
			'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1, 'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_QUIT_AT_FINISH': 1, 'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_WEAPON_DEBUG': 1,
			'WIPEOUT_BILLBOARD_CAM': 1, 'WIPEOUT_PLACE_MARKERS': 1,
			'WIPEOUT_KEYS': view_keys(race_s), 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_NO_VSYNC': 1,
			'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_FULLSCREEN': 1, 'WIPEOUT_WINDOW': '0',
			'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0', 'SDL_MAC_BACKGROUND_APP': '0',
			'WIPEOUT_FRAME_LOG': os.path.join(out, tag + '.csv'), 'WIPEOUT_TIMEOUT': 1500,
		})
		if scrub:
			env['WIPEOUT_TOD_SCRUB'] = scrub
		t0 = time.time()
		run(out, tag, env, [], 1.0 / 60.0, quit_after=a.quit_at or 900, binary=BIN)
		wall = time.time() - t0
		log = open(os.path.join(out, tag + '.log')).read()
		fps, low, finish = '-', '-', None
		for l in log.splitlines():
			if l.startswith('autopilot: PERF'):
				kv = dict(x.split('=') for x in l.split()[2:] if '=' in x)
				fps = kv.get('mean_fps', '-')
				lo = kv.get('low1%', '').rstrip('ms')
				low = '%.0f' % (1000.0 / float(lo)) if lo else '-'
			if l.startswith('autopilot: FINISH at GO+'):
				finish = float(l.split('GO+')[1].rstrip('s'))
		drawn = [l.split('scalers ')[1].split(',')[0] for l in log.splitlines() if l.startswith('metal: scalers ')]
		if drawn:
			print('    drawn at %s' % drawn[-1], flush=True)
		results.append((rn, name, cname, fps, low, wall, finish))
		print('    %s fps, 1%% low %s fps, finished at GO+%s, %.0f s%s'
		      % (fps, low, '%.0f s' % finish if finish else '-', wall, '' if finish else '  (did not finish)'), flush=True)
	labels = [cn for k, cn in classes]
	lines = []
	for rn, rv in rows:
		lines.append('%s  (fps, 1%% low)' % rn.upper())
		lines.append('%-13s' % '' + ''.join('%16s' % l for l in labels))
		for c, name in CIRCUITS:
			cells = []
			for l in labels:
				hit = [r for r in results if r[0] == rn and r[1] == name and r[2] == l]
				cells.append('%16s' % ('%s (%s)' % (hit[0][3], hit[0][4]) if hit else '-'))
			if any(cell.strip() != '-' for cell in cells):
				lines.append('%-13s' % name + ''.join(cells))
		lines.append('')
	lines.append('%-13s' % 'mean fps' + ''.join('%14s' % rn.upper() for rn, rv in rows))
	for c, name in CIRCUITS:
		cells = []
		for rn, rv in rows:
			hit = [r for r in results if r[0] == rn and r[1] == name and r[3] != '-']
			cells.append('%14s' % ('%.0f' % (sum(float(r[3]) for r in hit) / len(hit)) if hit else '-'))
		if any(cell.strip() != '-' for cell in cells):
			lines.append('%-13s' % name + ''.join(cells))
	lines.append('\n%d races in %.1f minutes' % (len(results), (time.time() - t_all) / 60.0))
	text = '\n'.join(lines) + '\n'
	open(os.path.join(out, 'summary.txt'), 'w').write(text)
	print('\n' + text)


if __name__ == '__main__':
	main()

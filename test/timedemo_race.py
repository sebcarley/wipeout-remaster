#!/usr/bin/env python3
"""THE RACE TIMEDEMO: every circuit raced in full under CINEMATIC as a player
races it - a fair field round you, no MAYHEM, three changes of light.

The author, 23 Oct: the cinematic timedemo "can drop from 80's to crawl to 30's ...
maybe with less mayhem, and a more realistic race, with fewer time of day
changes". MEASURED that day, that timedemo's crawl was its DAY: a clock step
every six to eight seconds, each one a rebake of the irradiance volume that
takes five seconds on Karbonis and twelve on Altima (where it never landed
before the next step), so the bake ran for nearly the whole race - and the
hills in the ray structure had made it 2.2x heavier. The vapour ropes read
+0.3 ms. So this timedemo is what a race costs, not what a bake costs:

- THREE STEPS of the clock, at a quarter, a half and three quarters of the
  race, five hours each from the MORNING sun: late morning, evening, night.
  Each step is a rebake, spread over the frames after it (a few milliseconds
  a frame now - the slice follows a GPU budget), and every one lands long
  before the next. The lamps and studs come on at the third.
- NO MAYHEM. The AI fires what it picks up, on MEDIUM, STANDARD AI WEAPONS,
  EXTRA WEAPONS on - your save's RIVALS and assists as the harness pins them.
- YOU ARE HELD IN FOURTH (WIPEOUT_HOLD_RANK): PRO AUTOPILOT flies, never
  passing the ship in third, so the field stays round you and ships behind
  you have something to fire at. (The cinematic timedemo's PRO lead alone or
  the scripted ship last are both empty frames.)
- Everything else as test/timedemo_cinematic.py: both classes, a team a race,
  the billboard cam, place markers, chase / low chase / cockpit every 15 s,
  a fixed sixtieth of race a frame, vsync off, Metal SPATIAL FXAA HDR, the
  screen from test/screen.txt.

	python3 test/timedemo_race.py [--mute] [--no-markers] [--venom | --rapier] [--only CIRCUIT] [--steps N] [--day]

--steps N spreads N five-hour steps evenly (0 for a race at the morning sun
only); --day is the cinematic timedemo's whole day, for an A/B of the two.
Summary and frame logs in timedemo-race-<date>/. Needs
build-xcode/Debug/wipeout. Standard library only.
"""
import sys, os, re, time, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, screen
from timedemo import BIN, CIRCUITS, TEAMS, PILOTS, PHOTOREAL, MORNING, SCRUB_HOURS_A_SECOND, day_scrub, view_keys
from timedemo_cinematic import CLASSES, RACE_S

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STEP_HOURS = 5.0
HOLD_RANK = 4
# What a wrapper sets before calling main(): test/timedemo_vector.py races the
# same timedemo under the VECTOR LOOK.
TITLE = 'RACE TIMEDEMO'
OUT_PREFIX = 'timedemo-race'
EXTRA_ENV = {}
DEFAULT_STEPS = 3


def race_scrub(race_s, steps):
	"""N steps of STEP_HOURS, evenly through the race (the first at
	race_s / (N + 1)), each a full press held just long enough."""
	if steps <= 0:
		return '', 0, 0.0
	every = race_s / (steps + 1)
	hold = STEP_HOURS / SCRUB_HOURS_A_SECOND
	return '%.3f:1:%.4f:%.3f:%d' % (every, hold, every, steps), steps, every


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('--mute', action='store_true')
	ap.add_argument('--only', default=None, help='one circuit by name')
	ap.add_argument('--venom', action='store_true', help='VENOM races only')
	ap.add_argument('--rapier', action='store_true', help='RAPIER races only')
	ap.add_argument('--no-markers', action='store_true', help='no PLACE MARKERS over the rivals')
	ap.add_argument('--steps', type=int, default=DEFAULT_STEPS, help='clock steps of five hours (default %d; 0 none)' % DEFAULT_STEPS)
	ap.add_argument('--day', action='store_true', help="the cinematic timedemo's whole day instead")
	ap.add_argument('--quit-at', type=float, default=None, help='end every race this many seconds after GO (a dry run)')
	a = ap.parse_args()
	if not os.path.exists(BIN):
		sys.exit('No build at %s' % BIN)
	classes = [c for c in CLASSES if not (a.venom and c[0] == 1) and not (a.rapier and c[0] == 0)]
	plan = [(c, n, k, cn) for c, n in CIRCUITS for k, cn in classes
	        if not a.only or n.lower() == a.only.lower()]
	if not plan:
		sys.exit('Nothing to race: check --only')
	out = os.path.join(REPO, time.strftime(OUT_PREFIX + '-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	minutes = sum(RACE_S[k][c] * 1.3 for c, n, k, cn in plan) / 60.0
	print('%s - %d races, three laps each, held in %s, on the %s - about %.0f minutes. Leave it running.'
	      % (TITLE, len(plan), '4th' if HOLD_RANK == 4 else '%dth' % HOLD_RANK,
	         'MSI fullscreen' if screen() == 'msi' else 'laptop screen', minutes), flush=True)
	t_all = time.time()
	rows = []
	for i, (c, name, k, cname) in enumerate(plan):
		tag = '%02d-%s-%s' % (i + 1, name.lower(), cname.lower())
		pilot = (i % 4) * 2 + (i // 4) % 2
		race_s = RACE_S[k][c]
		if a.day:
			scrub, steps, every = day_scrub(race_s)
			what = 'a day in %d steps every %.1f s' % (steps, every)
		else:
			scrub, steps, every = race_scrub(race_s, a.steps)
			what = ('%d steps of %.0f h every %.1f s' % (steps, STEP_HOURS, every)) if steps else 'the morning sun throughout'
		print('\n[%d/%d] %s - %s - %s (%s), %s'
		      % (i + 1, len(plan), name.upper(), cname.upper(), TEAMS[pilot // 2], PILOTS[pilot], what), flush=True)
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_SUN': MORNING,
			'WIPEOUT_CIRCUIT': c, 'WIPEOUT_CLASS': k, 'WIPEOUT_PILOT': pilot,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 1,
			'WIPEOUT_HOLD_RANK': HOLD_RANK,
			'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1, 'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_QUIT_AT_FINISH': 1, 'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_WEAPON_DEBUG': 1,
			'WIPEOUT_BILLBOARD_CAM': 1,
			'WIPEOUT_PLACE_MARKERS': 0 if a.no_markers else 1,
			'WIPEOUT_KEYS': view_keys(race_s), 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_NO_VSYNC': 1,
			'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_FULLSCREEN': 1, 'WIPEOUT_WINDOW': '0',
			'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0', 'SDL_MAC_BACKGROUND_APP': '0',
			'WIPEOUT_FRAME_LOG': os.path.join(out, tag + '.csv'), 'WIPEOUT_TIMEOUT': 1500,
		})
		if scrub:
			env['WIPEOUT_TOD_SCRUB'] = scrub
		env.update(EXTRA_ENV)
		t0 = time.time()
		run(out, tag, env, [], 1.0 / 60.0, quit_after=a.quit_at or 900, binary=BIN)
		wall = time.time() - t0
		log = open(os.path.join(out, tag + '.log')).read()
		fps, low, finish, bakes = '-', '-', None, []
		for l in log.splitlines():
			if l.startswith('autopilot: PERF'):
				kv = dict(x.split('=') for x in l.split()[2:] if '=' in x)
				fps = kv.get('mean_fps', '-')
				lo = kv.get('low1%', '').rstrip('ms')
				low = '%.0f' % (1000.0 / float(lo)) if lo else '-'
			if l.startswith('autopilot: FINISH at GO+'):
				finish = float(l.split('GO+')[1].rstrip('s'))
			if l.startswith('gi: baked') and 'swapped in' in l:
				m = re.search(r'over (\d+) frames \(([\d.]+) ms', l)
				if m:
					bakes.append('%s frames (%.1f s)' % (m.group(1), float(m.group(2)) / 1000.0))
		shots = log.count(' fired type ')
		drawn = [l.split('scalers ')[1].split(',')[0] for l in log.splitlines() if l.startswith('metal: scalers ')]
		if drawn:
			print('    drawn at %s' % drawn[-1], flush=True)
		if bakes:
			print('    rebakes: %s' % '; '.join(bakes), flush=True)
		rows.append((name, cname, TEAMS[pilot // 2], fps, low, wall, shots, finish))
		print('    %s fps, 1%% low %s fps, %d weapons fired, finished at GO+%s, %.0f s%s'
		      % (fps, low, shots, '%.0f s' % finish if finish else '-', wall,
		         '' if finish else '  (did not finish)'), flush=True)
	lines = ['%-13s %-7s %-11s %6s fps  1%% low %5s fps  %4d weapons  race %9s  %5.0f s wall'
	         % (n, cl, t, f, lo, sh, '%.0f s' % fin if fin else 'no finish', w)
	         for n, cl, t, f, lo, w, sh, fin in rows]
	labels = [cn for k, cn in classes]
	lines.append('')
	lines.append('%-13s' % 'fps (1% low)' + ''.join('%14s' % l for l in labels))
	for c, name in CIRCUITS:
		cells = []
		for l in labels:
			hit = [row for row in rows if row[0] == name and row[1] == l]
			cells.append('%14s' % ('%s (%s)' % (hit[0][3], hit[0][4]) if hit else '-'))
		if any(cell.strip() != '-' for cell in cells):
			lines.append('%-13s' % name + ''.join(cells))
	lines.append('\n%d races in %.1f minutes' % (len(rows), (time.time() - t_all) / 60.0))
	text = '\n'.join(lines) + '\n'
	open(os.path.join(out, 'summary.txt'), 'w').write(text)
	print('\n' + text)


if __name__ == '__main__':
	main()
